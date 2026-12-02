"""Local editor server. Only these fixed PlatformIO commands can be launched."""
import argparse
import fcntl
import hmac
import json
import mimetypes
import os
import re
import secrets
import shutil
import subprocess
import tempfile
import threading
import time
from hashlib import sha256
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from compiler import HERE, OUTPUT, ROOT, build_output, import_image, partition_size

from tft_fonts import tft_fonts

ENVIRONMENTS = ("cyd-st7789", "cyd-ili9341")
BASELINE = dict(zip(ENVIRONMENTS, (728597, 728721)))
ROUTES = {
    "/": HERE / "web/index.html",
    "/editor.js": HERE / "web/editor.js",
    "/tuner.js": HERE / "web/tuner.js",
    "/draw.js": HERE / "web/draw.js",
    "/simulation.js": HERE / "web/simulation.js",
    "/style.css": HERE / "web/style.css",
    "/konva.min.js": HERE / "node_modules/konva/konva.min.js",
    "/default.json": HERE / "default.json",
    "/contract.json": HERE / "contract.json",
}
LOCK = threading.Lock()
MAX_BODY = 24 * 1024 * 1024
DEFAULT_APP_PARTITION = 0x140000


def fingerprint(env):
    build = ROOT / ".pio/build" / env
    sources = [ROOT / "platformio.ini", *sorted((ROOT / "include").rglob("*")),
               *sorted((ROOT / "src").rglob("*")), build / "firmware.bin", build / "partitions.bin"]
    value = sha256()
    for path in sources:
        if path.is_file():
            value.update(str(path.relative_to(ROOT)).encode() + b"\0")
            value.update(sha256(path.read_bytes()).digest())
    return value.hexdigest()


def replace_layout(content):
    with tempfile.NamedTemporaryFile(dir=OUTPUT.parent, prefix=".layout-", delete=False) as handle:
        path = handle.name
        handle.write(content)
    os.chmod(path, 0o644)
    os.replace(path, OUTPUT)


def run_pio(env, upload=False):
    executable = shutil.which("pio")
    if executable is None:
        raise ValueError("PlatformIO (pio) indisponível no PATH")
    command = [executable, "run", "-e", env]
    if upload:
        command += ["-t", "upload"]
    try:
        result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=360,
                                env={**os.environ, "PLATFORMIO_FORCE_COLOR": "0"})
    except subprocess.TimeoutExpired as error:
        raise ValueError("O PlatformIO excedeu o tempo limite") from error
    log = (result.stdout + result.stderr)[-36_000:]
    if result.returncode:
        raise BuildError("O PlatformIO terminou com erro", log)
    return log


class BuildError(ValueError):
    def __init__(self, message, log):
        super().__init__(message)
        self.log = log


def resource_limit(env):
    partitions = ROOT / ".pio/build" / env / "partitions.bin"
    return partition_size(partitions) if partitions.is_file() else DEFAULT_APP_PARTITION


def compiled_metrics(env, log):
    build = ROOT / ".pio/build" / env
    flash, ram = (re.search(rf"{kind}:.*?used (\d+) bytes from (\d+) bytes", log)
                  for kind in ("Flash", "RAM"))
    if not flash or not ram:
        raise BuildError("Não foi possível confirmar os tamanhos do firmware", log)
    flash_bytes, pio_limit = map(int, flash.groups())
    ram_bytes, ram_limit = map(int, ram.groups())
    partition = partition_size(build / "partitions.bin")
    binary = (build / "firmware.bin").stat().st_size
    if max(flash_bytes, binary) > min(partition, pio_limit):
        raise BuildError("O binário excede a partição da aplicação", log)
    return {"flash": flash_bytes, "binary": binary, "partition": partition, "ram": ram_bytes,
            "ramLimit": ram_limit, "baseline": BASELINE[env], "env": env, "log": log}


class Handler(BaseHTTPRequestHandler):
    server_version = "NeoDesigner/1.0"

    @property
    def host(self):
        return f"127.0.0.1:{self.server.server_port}"

    def reply(self, body, mime, status=200):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("Content-Security-Policy", "default-src 'self'; img-src 'self' data:; "
                         "style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def send_json(self, body, status=200):
        self.reply(json.dumps(body, ensure_ascii=False).encode(), "application/json; charset=utf-8", status)

    def valid_host(self):
        return self.headers.get("Host") == self.host

    def do_GET(self):
        if not self.valid_host():
            return self.send_json({"error": "Host inválido"}, 403)
        if self.path == "/fonts.json":
            return self.send_json(tft_fonts())
        if self.path == "/api/session":
            return self.send_json({"token": self.server.token, "envs": ENVIRONMENTS})
        if self.path == "/api/current":
            with LOCK:
                try:
                    record = json.loads(self.server.project_path.read_text())
                    if record["layout"] == sha256(OUTPUT.read_bytes()).hexdigest():
                        return self.send_json(record["project"])
                except (OSError, ValueError, KeyError):
                    pass
            return self.send_json(None)
        path = ROUTES.get(self.path)
        if path is None or not path.is_file():
            return self.send_json({"error": "Recurso inexistente"}, 404)
        self.reply(path.read_bytes(), mimetypes.guess_type(path)[0] or "application/octet-stream")

    def do_POST(self):
        if (not self.valid_host() or self.headers.get("Origin") != f"http://{self.host}" or
                not hmac.compare_digest(self.headers.get("X-Designer-Token", ""), self.server.token)):
            return self.send_json({"error": "Pedido recusado"}, 403)
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= MAX_BODY or self.headers.get_content_type() != "application/json":
                return self.send_json({"error": "Pedido JSON inválido ou demasiado grande (24 MiB)"}, 413)
            data = json.loads(self.rfile.read(length))
            if not isinstance(data, dict):
                raise ValueError("Esperado um objeto JSON")
            self.send_json(self.dispatch(data))
        except BuildError as error:
            self.send_json({"error": str(error), "log": error.log}, 422)
        except (ValueError, KeyError, TypeError, RecursionError, OSError) as error:
            self.send_json({"error": str(error)}, 422)

    def dispatch(self, data):
        if self.path == "/api/import":
            return import_image(data.get("name"), data.get("data"))
        if self.path == "/api/assets":
            env = data.get("env")
            if env not in ENVIRONMENTS:
                env = ENVIRONMENTS[0]
            return build_output(data.get("project"), clip_previews=True, resource_limit=resource_limit(env))[1]
        if self.path not in ("/api/export", "/api/build", "/api/prepare-flash", "/api/flash"):
            raise ValueError("Ação local desconhecida")
        env = data.get("env")
        if env not in ENVIRONMENTS:
            raise ValueError("Ambiente PlatformIO inválido")
        with LOCK, self.server.lock_path.open("a") as interprocess:
            fcntl.flock(interprocess, fcntl.LOCK_EX)
            return self.firmware(data, env)

    def firmware(self, data, env):
        if self.path in ("/api/build", "/api/export"):
            self.server.challenge = None
            self.server.built = None
            project = data.get("project")
            header, stats = build_output(project, resource_limit=resource_limit(env))
            original = OUTPUT.read_bytes()
            updated = header.encode()
            if original != updated:
                replace_layout(updated)
            try:
                result = compiled_metrics(env, run_pio(env))
                # Keep the exported JSON and its generated header associated across restarts.
                record = {"layout": sha256(updated).hexdigest(), "project": project}
                pending = self.server.project_path.with_suffix(".tmp")
                pending.write_text(json.dumps(record, ensure_ascii=False))
                pending.replace(self.server.project_path)
            except BaseException:
                if original != updated:
                    replace_layout(original)
                raise
            self.server.built = (env, fingerprint(env))
            return {**result, "resources": stats["bytes"], "header": header if self.path == "/api/export" else None}
        current = (env, fingerprint(env))
        if self.server.built != current:
            raise ValueError("Compila este projeto e ambiente antes de gravar o ESP32")
        if self.path == "/api/prepare-flash":
            nonce = secrets.token_urlsafe(24)
            self.server.challenge = (nonce, current, time.monotonic() + 90)
            return {"nonce": nonce, "port": "/dev/ttyUSB0"}
        challenge, self.server.challenge = self.server.challenge, None
        if (not challenge or (data.get("nonce"), current) != challenge[:2] or
                time.monotonic() > challenge[2] or data.get("confirm") != "Gravar ESP32"):
            raise ValueError("É necessária confirmação explícita para gravar o ESP32")
        return {"log": run_pio(env, upload=True)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=18321)
    args = parser.parse_args()
    state = ROOT / ".pio"
    state.mkdir(exist_ok=True)
    with ThreadingHTTPServer(("127.0.0.1", args.port), Handler) as server:
        server.token = secrets.token_urlsafe(32)
        server.built = server.challenge = None
        server.lock_path = state / "neo-designer.lock"
        server.project_path = state / "neo-designer-project.json"
        print(f"NEO UI DESIGNER · http://127.0.0.1:{server.server_port}/", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
