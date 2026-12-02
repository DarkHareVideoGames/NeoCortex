import {paint} from './draw.js';
import {tickTuner} from './tuner.js';
import {effects, enabled, invoke, notes, reading, shown, sim, trackActions} from './simulation.js';

const $ = id => document.getElementById(id);
const read = async url => {
  const response = await fetch(url);
  if (!response.ok) throw new Error(`Falha ao carregar ${url}`);
  return response.json();
};
const [contract, original, session, current] = await Promise.all(
  ['/contract.json', '/default.json', '/api/session', '/api/current'].map(read)
).catch(error => {
  $('status').textContent = error.message;
  $('status').dataset.error = 'true';
  throw error;
});

function withRequiredScreens(candidate) {
  for (const id of Object.keys(contract.screens)) candidate.screens[id] ??= [];
  return candidate;
}
let project = withRequiredScreens(current || original);
let screen = 'Performance';
let selected = new Set();
let preview = false;
let busy = false;
let confirmedBuild = null;
let buildMetrics = null;
let clipboard = [];
let timer, resourceRun = 0, stats = null;
let stageNodes = new Map(), drag = null, marquee = null, contact = null;
let sequence = 0;
const undo = [], redo = [];
const imageCache = new Map();
const width = 320, height = 240;
const stage = new Konva.Stage({container: 'stage', width, height});
const drawing = new Konva.Layer();
const overlay = new Konva.Layer();
stage.add(drawing, overlay);
const transformer = new Konva.Transformer({
  rotateEnabled: false, flipEnabled: false, keepRatio: false, ignoreStroke: true,
  borderStroke: '#c99547', anchorStroke: '#c99547', anchorFill: '#202020', anchorSize: 7,
  boundBoxFunc: (before, after) => {
    const z = zoom();
    return after.width < z || after.height < z || after.x < 0 || after.y < 0 ||
      after.x + after.width > width * z + 0.1 || after.y + after.height > height * z + 0.1 ? before : after;
  }
});
const localeBytes = new Intl.NumberFormat('pt-PT');
const bytes = n => `${localeBytes.format(n)} B`;
const elements = () => project.screens[screen];
const picked = () => elements().filter(e => selected.has(e.id));
const editable = () => picked().filter(e => !e.locked);
const zoom = () => Number($('zoom').value);
const clamp = (n, low, high) => Math.min(high, Math.max(low, n));
const hasOwn = (object, key) => Object.hasOwn(object, key);
const geometry = e => [e.x, e.y, e.w, e.h];
const bounds = e => e.touch ?? geometry(e);
const within = (pos, r) => pos && pos.x >= r[0] && pos.y >= r[1] && pos.x < r[0] + r[2] && pos.y < r[1] + r[3];
const snap = n => project.grid.snap ? Math.round(n / project.grid.size) * project.grid.size : Math.round(n);

function status(message, error = false) {
  $('status').textContent = message;
  $('status').dataset.error = String(error);
}

async function api(path, body) {
  const response = await fetch(`/api/${path}`, {
    method: 'POST', headers: {'Content-Type': 'application/json', 'X-Designer-Token': session.token},
    body: JSON.stringify(body)
  });
  const result = await response.json();
  if (result.log) {
    $('log').textContent = result.log;
    $('show-log').hidden = false;
  }
  if (!response.ok) throw new Error(result.error);
  return result;
}

function el(tag, attrs = {}, ...children) {
  const node = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === 'className') node.className = v;
    else if (typeof v === 'boolean') node[k] = v;
    else if (v !== undefined) node.setAttribute(k, v);
  }
  node.append(...children);
  return node;
}

function options(entries) { return entries.map(([value, name]) => el('option', {value}, name)); }
function selectControl(entries, value, change) {
  const input = el('select', {}, ...options(entries));
  input.value = value;
  input.addEventListener('change', () => change(input.value));
  return input;
}
function inputControl(attrs, value, change, event = 'change') {
  const input = el('input', attrs);
  if (attrs.type === 'checkbox') input.checked = value;
  else input.value = value;
  input.addEventListener(event, () => change(attrs.type === 'checkbox' ? input.checked :
    attrs.type === 'number' ? input.valueAsNumber : input.value, input));
  return input;
}
function button(label, title, action) {
  const node = el('button', {type: 'button', title}, label);
  node.addEventListener('click', action);
  return node;
}
function field(label, input) {
  if (input.matches('select, input')) input.setAttribute('aria-label', label);
  return el('label', {className: 'field'}, el('span', {}, label), input);
}
const check = (label, input) => el('label', {className: 'row'}, input, label);

function snapshot() { return {project: structuredClone(project), screen, selection: [...selected]}; }
function same(a, b) { return JSON.stringify(a) === JSON.stringify(b); }
function mutate(change) {
  if (busy) return;
  const before = snapshot();
  change();
  if (!same(before.project, project)) {
    undo.push(before);
    if (undo.length > 60) undo.shift();
    redo.length = 0;
    stats = null;
    scheduleStats();
  }
  render();
}
function restore(from, to) {
  if (busy || !from.length) return;
  to.push(snapshot());
  const state = from.pop();
  ({project, screen} = state);
  selected = new Set(state.selection);
  stats = null;
  render();
  scheduleStats();
}
function selectId(id, multi = false) {
  if (!multi) selected.clear();
  if (id) {
    if (multi && selected.has(id)) selected.delete(id);
    else selected.add(id);
  }
}

function changeScreen(page) {
  screen = page;
  selected.clear();
  render();
}
function temporaryId(prefix = 'elemento') {
  const used = new Set(elements().map(e => e.id));
  let id;
  do { id = `${prefix.slice(0, 40)}-${++sequence}`; } while (used.has(id));
  return id;
}

function addElement(type, at = [92, 82]) {
  const sizes = {
    Text: [115, 16], Dynamic: [130, 16], Image: [58, 46], Icon: [24, 24],
    Rectangle: [76, 35], Circle: [32, 32], Line: [80, 1], Button: [73, 31],
    Slider: [130, 12], Knob: [36, 36], Switch: [40, 20], Led: [11, 11],
    Progress: [130, 10], Meter: [240, 32], Chain: [200, 21], Presets: [200, 25]
  };
  const [w, h] = sizes[type];
  const e = {id: temporaryId(type.toLowerCase()), type,
    x: clamp(snap(at[0]), 0, width - w), y: clamp(snap(at[1]), 0, height - h), w, h};
  if (['Text', 'Button'].includes(type)) e.text = contract.types[type];
  if (['Rectangle', 'Button', 'Chain', 'Presets'].includes(type)) e.bg = '#202020';
  if (['Circle', 'Line', 'Slider', 'Progress', 'Meter'].includes(type)) e.color = '#be2828';
  if (type === 'Button') Object.assign(e, {align: 'center', valign: 'center', border: '#353535'});
  if (type === 'Dynamic') e.binding = 'preset.name';
  if (['Led', 'Switch'].includes(type)) Object.assign(e, {binding: 'bluetooth.connected', color: '#777777', activeColor: '#80cc90'});
  if (['Slider', 'Knob', 'Progress'].includes(type)) e.binding = 'effect.parameter.position';
  if (type === 'Meter') Object.assign(e, {binding: 'tuner.centered', activeColor: '#80cc90', inactiveColor: '#777777'});
  return e;
}

function renderLayers() {
  const list = $('layers');
  const scrolled = list.scrollTop;
  const children = [...elements()].reverse().map(e => {
    const name = button(e.id, contract.types[e.type], event => {
      selectId(e.id, event.shiftKey || event.ctrlKey || event.metaKey);
      render();
    });
    name.className = 'layer-name';
    const visibility = button(e.visible === false ? '○' : '●', e.visible === false ? 'Mostrar camada' : 'Ocultar camada',
      () => mutate(() => { e.visible = e.visible === false; }));
    const locked = button(e.locked ? '◆' : '◇', e.locked ? 'Desbloquear camada' : 'Bloquear camada',
      () => mutate(() => { e.locked = !e.locked; }));
    for (const b of [visibility, locked]) b.setAttribute('aria-label', `${b.title} ${e.id}`);
    visibility.disabled = isCalibration(e);
    locked.disabled = isCalibration(e);
    visibility.classList.toggle('off', e.visible === false);
    locked.classList.toggle('off', !e.locked);
    return el('div', {className: `layer${selected.has(e.id) ? ' selected' : ''}`, 'data-layer': e.id},
      name, visibility, locked);
  });
  list.replaceChildren(...children);
  list.scrollTop = scrolled;
  $('layer-count').textContent = elements().length;
}
const isCalibration = e => screen === 'Calibrate' && /^cross-[0-3]-[hv]$/.test(e.id);

function updateRect(key, n, input, rect, size) {
  if (!Number.isFinite(n)) { input.value = rect[key]; return; }
  const [x, y, w, h] = rect;
  const [W, H] = size;
  const max = [W - w, H - h, W - x, H - y][key];
  rect[key] = clamp(Math.round(n), key < 2 ? 0 : 1, max);
}
function rectFields(values, names, size, set, disabled = false) {
  return el('div', {className: 'field-row four'}, ...names.map((name, i) =>
    field(name, inputControl({type: 'number', min: i < 2 ? 0 : 1, max: size[i % 2], disabled}, values[i], (n, input) => {
      const updated = [...values];
      updateRect(i, n, input, updated, size);
      mutate(() => set(updated));
    }))));
}

function propertyDetails(key, title, ...children) {
  const details = el('details', {'data-property': key}, el('summary', {}, title), ...children);
  return details;
}

function cropPicker(asset, current, onCrop) {
  const box = el('div', {className: 'crop-picker', title: 'Arrasta para escolher a região de origem'});
  const image = el('img', {src: `data:image/png;base64,${asset.png}`, alt: 'Imagem de origem para recorte', draggable: false});
  const outline = el('span', {className: 'crop-outline', 'aria-hidden': 'true'});
  box.append(image, outline);
  const mark = ([x, y, w, h]) => {
    Object.assign(outline.style, {left: `${100*x/asset.w}%`, top: `${100*y/asset.h}%`,
      width: `${100*w/asset.w}%`, height: `${100*h/asset.h}%`});
  };
  mark(current);
  let start;
  const coordinates = at => {
    const rect = box.getBoundingClientRect();
    return [clamp(Math.round((at.clientX-rect.x)*asset.w/rect.width),0,asset.w),
      clamp(Math.round((at.clientY-rect.y)*asset.h/rect.height),0,asset.h)];
  };
  const dragRect = event => {
    const p = coordinates(event);
    return [Math.min(start[0],p[0]), Math.min(start[1],p[1]), Math.abs(p[0]-start[0]), Math.abs(p[1]-start[1])];
  };
  box.addEventListener('pointerdown', event => {
    if (event.button !== 0) return;
    start = coordinates(event);
    box.setPointerCapture(event.pointerId);
  });
  box.addEventListener('pointermove', event => { if (start) mark(dragRect(event)); });
  box.addEventListener('pointerup', event => {
    if (!start) return;
    const rect = dragRect(event);
    start = null;
    if (rect[2] && rect[3]) onCrop(rect);
    else mark(current);
  });
  box.addEventListener('pointercancel', () => { start = null; mark(current); });
  return box;
}

function renderProperties() {
  const panel = $('properties');
  const open = new Set([...panel.querySelectorAll('details[open]')].map(e => e.dataset.property));
  const scroll = panel.scrollTop;
  const group = picked();
  $('selection-label').textContent = group.length === 1 ? group[0].id : `${group.length} selecionados`;
  if (!group.length) {
    panel.replaceChildren(el('p', {className: 'hint'}, 'Seleciona uma camada no canvas ou na lista.'));
    return;
  }
  if (group.length > 1) {
    const buttonGroup = (legend, buttons) => el('div', {}, el('h2', {}, legend),
      el('div', {className: 'icon-row'}, ...buttons.map(([label, title, fn]) => button(label, title, fn))));
    panel.replaceChildren(
      buttonGroup('Alinhar', [['←','Esquerda',()=>align('x','start')], ['↔','Centro horizontal',()=>align('x','center')],
        ['→','Direita',()=>align('x','end')], ['↑','Topo',()=>align('y','start')],
        ['↕','Centro vertical',()=>align('y','center')], ['↓','Base',()=>align('y','end')]]),
      buttonGroup('Distribuir', [['↔','Distribuir horizontalmente',()=>distribute('x')],
        ['↕','Distribuir verticalmente',()=>distribute('y')]]));
    for (const b of panel.querySelectorAll('.icon-row button')) b.setAttribute('aria-label', b.title);
    return;
  }

  const e = group[0];
  const frozen = isCalibration(e);
  const controls = [];
  const set = (key, value) => mutate(() => {
    if (value === '') delete e[key];
    else e[key] = value;
  });
  const select = (name, key, values, fallback = '') => field(name,
    selectControl(values, e[key] ?? fallback, value => set(key, value)));
  const text = (name, key) => field(name, inputControl({type: 'text', maxlength: 128}, e[key] ?? '', value => set(key, value)));
  const numeric = (name, key, min, max, initial) => field(name,
    inputControl({type: 'number', min, max}, e[key] ?? initial, (value, input) => {
      if (Number.isFinite(value)) set(key, clamp(Math.round(value), min, max));
      else input.value = e[key] ?? initial;
    }));
  const color = (name, key, fallback) => field(name, el('span', {className: 'color-control', 'data-empty': String(!e[key])},
    inputControl({type: 'color', 'aria-label': name}, e[key] ?? fallback, value => set(key, value)),
    button('×', `Limpar ${name.toLowerCase()}`, () => set(key, ''))));
  const colorRow = (prefix = '') => el('div', {className: 'color-row'},
    color('Cor', prefix ? prefix + 'Color' : 'color', '#dedede'),
    color('Fundo', prefix ? prefix + 'Bg' : 'bg', '#202020'),
    color('Contorno', prefix ? prefix + 'Border' : 'border', '#353535'));
  controls.push(field('ID', inputControl({type: 'text', maxlength: 48, disabled: frozen}, e.id, (value, input) => {
    if (!/^[\w-]{1,48}$/.test(value) || elements().some(other => other !== e && other.id === value)) {
      input.value = e.id;
      return status('O ID deve ser único e usar letras, números, hífen ou underscore.', true);
    }
    mutate(() => { selected.delete(e.id); e.id = value; selected.add(value); });
  })));
  controls.push(field('Tipo', el('span', {}, contract.types[e.type])));
  controls.push(rectFields(geometry(e), ['X', 'Y', 'Larg.', 'Alt.'], [width, height],
    ([x,y,w,h]) => Object.assign(e, {x,y,w,h}), frozen || e.locked));
  controls.push(el('div', {className: 'checks'},
    check('Visível', inputControl({type: 'checkbox', disabled: frozen}, e.visible !== false, value => set('visible', value))),
    check('Bloqueado', inputControl({type: 'checkbox', disabled: frozen}, Boolean(e.locked), value => set('locked', value)))));
  if (['Text','Dynamic','Button'].includes(e.type)) controls.push(text('Texto', 'text'));
  controls.push(colorRow(), numeric('Raio dos cantos', 'radius', 0, 120, 0));
  if (['Text','Dynamic','Button','Chain','Presets'].includes(e.type)) {
    controls.push(el('div', {className: 'field-row'}, select('Fonte', 'font', Object.entries(contract.fonts), 'Classic'),
      numeric('Escala da fonte', 'size', 1, 4, 1),
      select('Alinhamento', 'align', [['left','Esquerda'],['center','Centro'],['right','Direita']], 'left'),
      select('Alinhamento vertical', 'valign', [['top','Topo'],['center','Meio'],['bottom','Base']], 'top')));
  }
  if (e.type === 'Chain') controls.push(select('Formato', 'variant', [['row','Linha'],['compact','Compacto']], 'row'));
  if (['Needle','Strobe','Arc','Digits'].includes(e.type)) controls.push(propertyDetails('meter','Geometria do afinador',
    numeric('Espessura','stroke',1,12,3),
    ...(e.type === 'Digits' ? [] : [
      numeric('Segmentos','segments',4,64,32), numeric('Espaçamento (%)','gap',1,95,32),
      numeric('Escala (± cents)','scale',10,100,50),
      check('Triângulos centrais',inputControl({type:'checkbox'},e.triangles!==false,value=>set('triangles',value)))
    ])));
  controls.push(propertyDetails('states', 'Estados',
    el('h2', {}, 'Ativo'), colorRow('active'), el('h2', {}, 'Inativo'), colorRow('inactive'),
    el('h2', {}, 'Pressionado'), colorRow('pressed')));

  const bindingList = [['', '—'], ...Object.keys(contract.bindings).map(key => [key, key])];
  const bindingKeys = [['binding','Binding de dados'], ['condition','Visível se'], ['unless','Oculto se'], ['tint','Estado ativo se'], ['enabled','Disponível se']];
  const limits = bindingKeys.map(([key]) => contract.bindings[e[key]] || 1).filter(n => n > 1);
  if (e.type === 'Chain') limits.push(7);
  if (e.type === 'Presets') limits.push(5);
  const maxIndex = limits.length ? Math.min(...limits) - 1 : 6;
  controls.push(propertyDetails('bindings', 'Dados e ações',
    ...bindingKeys.map(([key, title]) => field(title, selectControl(bindingList, e[key] || '', value => {
      mutate(() => {
        if (value) e[key] = value;
        else delete e[key];
        if (contract.bindings[value] > 1) e.index = Math.min(e.index ?? 0, contract.bindings[value] - 1);
      });
    }))),
    numeric('Índice de dados (base 0)', 'index', 0, maxIndex, 0),
    ...[['action','arg','Toque curto'], ['longAction','longArg','Toque prolongado']].flatMap(([key,arg,name]) => [
      field(name, selectControl([['','—'], ...Object.keys(contract.actions).filter(a => contract.actions[a][screen])
        .map(a => [a,a])], e[key] || '', value => mutate(() => {
        if (value) { e[key] = value; e[arg] = contract.actions[value][screen][0]; }
        else { delete e[key]; delete e[arg]; }
      }))),
      ...(e[key] && contract.actions[e[key]][screen].length > 1 ?
        [field(`${name} · argumento`, selectControl(contract.actions[e[key]][screen].map(value =>
          [String(value), e[key] === 'screen.navigate' ? contract.navigation[value] : String(value)]),
          String(e[arg] ?? 0), value => set(arg, Number(value))))] : [])
    ]),
    check('Área de toque independente', inputControl({type: 'checkbox', disabled: screen === 'Calibrate'}, Boolean(e.touch), value => {
      if (value) set('touch', geometry(e));
      else set('touch', '');
    })),
    ...(e.touch ? [rectFields(e.touch, ['Toque X', 'Y', 'Larg.', 'Alt.'], [width, height], value => set('touch', value))] : [])));

  if (e.footswitch) controls.push(propertyDetails('footswitch', 'Cores do footswitch',
    color('Amarelo A','yellowColor','#e8cc42'), color('Roxo B','purpleColor','#a35ddb')));
  if (e.binding === 'project.save_icon') controls.push(propertyDetails('pulse', 'Animação de SAVE',
    numeric('Ciclo (ms)', 'pulseMs', 0, 10000, 1800),
    numeric('Luminosidade mínima (%)', 'pulseMin', 0, e.pulseMax ?? 100, 25),
    numeric('Luminosidade máxima (%)', 'pulseMax', e.pulseMin ?? 25, 100, 100),
    color('Confirmado','successColor','#80cc90'), color('Erro','errorColor','#be2828')));

  if (['Image','Icon'].includes(e.type)) {
    const asset = project.assets[e.asset];
    const controlsImage = [field('Recurso', selectControl([['','—'], ...Object.entries(project.assets).map(([id, a]) => [id, a.name])],
      e.asset || '', value => mutate(() => { delete e.crop; if (value) e.asset = value; else delete e.asset; })))];
    if (asset) {
      const estimate = stats?.assets?.[screen]?.[e.id];
      const data = estimate && stats.previews[estimate.resource];
      const image = el('img', {className: 'asset-preview', src: `data:image/png;base64,${data || asset.png}`, alt: 'Pré-visualização do recurso e da transparência'});
      controlsImage.push(image, el('p', {className: 'hint'}, `${asset.w} × ${asset.h} de origem · ${estimate ? bytes(estimate.bytes) : e.visible === false ? '0 B (oculta)' : 'a calcular…'}`),
        select('Formato', 'format', Object.entries(contract.formats), 'rgb565'),
        select('Transparência', 'transparency', [['mask','Máscara'],['key','Cor-chave'],['none','Opaco']], 'mask'));
      if (asset.original) controlsImage.push(button('Guardar original','Descarregar o ficheiro importado',() => {
        const raw = Uint8Array.from(atob(asset.original), c => c.charCodeAt(0));
        download(asset.name,raw,'application/octet-stream');
      }));
      if (e.transparency === 'key') controlsImage.push(color('Cor-chave', 'key', '#ff00ff'));
      const crop = e.crop ?? [0,0,asset.w,asset.h];
      controlsImage.push(el('h2', {}, 'Recorte na origem'),
        cropPicker(asset, crop, value => set('crop', value)),
        el('p', {className: 'hint'}, 'Arrasta sobre a imagem para escolher o recorte.'),
        rectFields(crop, ['Recorte X', 'Recorte Y', 'Larg. recorte', 'Alt. recorte'], [asset.w, asset.h], value => set('crop', value)),
        button('Repor recorte', 'Usar a imagem completa', () => set('crop', '')));
    }
    controlsImage.push(button('Abrir biblioteca','Escolher imagem',() => openLibrary(e)),
      check('Máscara colorida', inputControl({type:'checkbox'}, Boolean(e.maskTint), value => set('maskTint',value))),
      check('Escurecer em bypass', inputControl({type:'checkbox'}, Boolean(e.dim), value => set('dim',value))));
    if (e.variants) for (const [family,id] of Object.entries(e.variants)) {
      controlsImage.push(field(family, selectControl(Object.entries(project.assets).map(([k,a]) => [k,a.name]), id,
        value => mutate(() => { e.variants[family] = value; }))));
    }
    controls.push(propertyDetails('resource', 'Imagem e recorte', ...controlsImage));
    if (!panel.querySelector('[data-property=resource]')) open.add('resource');
  }
  panel.replaceChildren(...controls);
  for (const details of panel.querySelectorAll('details')) details.open = open.has(details.dataset.property);
  panel.scrollTop = scroll;
}

function renderGrid() {
  if (!project.grid.visible || preview) return;
  const n = project.grid.size;
  for (let x = n; x < width; x += n) overlay.add(new Konva.Line({points: [x, 0, x, height], stroke: '#c9954735', strokeWidth: 0.5, listening: false}));
  for (let y = n; y < height; y += n) overlay.add(new Konva.Line({points: [0, y, width, y], stroke: '#c9954735', strokeWidth: 0.5, listening: false}));
}

function imageFor(e) {
  const family = reading(e.binding,e.index ?? 0,screen).text;
  const variant = e.variants?.[family];
  const id = variant ?? e.asset;
  if (!id || !project.assets[id]) return {};
  const statsEntry = stats?.assets?.[screen]?.[e.id];
  const estimate = variant ? statsEntry?.variants?.[family] : statsEntry;
  const data = estimate && stats.previews[estimate.resource];
  const source = data || project.assets[id].png;
  const key = data ? `preview-${screen}-${estimate.resource}` : id;
  if (!imageCache.has(key)) {
    const image = new Image();
    image.onload = () => drawing.batchDraw();
    image.src = `data:image/png;base64,${source}`;
    imageCache.set(key, image);
  }
  return {image: imageCache.get(key), converted: Boolean(data)};
}

function draw() {
  transformer.nodes([]);
  transformer.remove();
  drawing.destroyChildren();
  overlay.destroyChildren();
  stageNodes = new Map();
  const z = zoom();
  stage.size({width: width * z, height: height * z});
  stage.scale({x: z, y: z});
  const underlay = new Konva.Rect({x: 0, y: 0, width, height, fill: '#080808'});
  underlay.name('background');
  drawing.add(underlay);
  for (const e of elements()) {
    if (e.visible === false || (preview && !shown(e, screen))) continue;
    if (!shown(e, screen) && !selected.has(e.id)) continue;
    const node = new Konva.Shape({
      id: e.id, x: e.x, y: e.y, width: e.w, height: e.h,
      opacity: shown(e, screen) ? 1 : 0.42, draggable: !preview && !e.locked,
      listening: !preview, fill: 'transparent',
      sceneFunc: (context, shape) => {
        const {image, converted} = imageFor(e);
        paint(context._context, e, screen, image, converted, preview && contact?.id === e.id);
      },
      hitFunc: (ctx, shape) => {
        ctx.beginPath();
        ctx.rect(0, 0, e.w, e.h);
        ctx.fillStrokeShape(shape);
      }
    });
    if (!preview) {
      node.on('click tap', event => {
        if (event.evt.altKey || marquee) return;
        selectId(e.id, event.evt.shiftKey || event.evt.ctrlKey || event.evt.metaKey);
        render();
      });
      node.on('dragstart', () => startDrag(e));
      node.on('dragmove', () => moveDrag(e));
      node.on('dragend', endDrag);
    }
    drawing.add(node);
    stageNodes.set(e.id, node);
  }
  renderGrid();
  if ($('touch-zones').checked && !preview) {
    for (const e of elements()) {
      if ((!e.action && !e.longAction) || e.visible === false) continue;
      const [x,y,w,h] = bounds(e);
      overlay.add(new Konva.Rect({x,y,width:w,height:h, stroke:'#80cc90', strokeWidth: 0.7,
        dash:[3,2], listening:false, opacity:selected.has(e.id) ? 1 : 0.5}));
    }
  }
  overlay.add(transformer);
  if (!preview) transformer.nodes(editable().map(e => stageNodes.get(e.id)).filter(Boolean));
  drawing.batchDraw();
  overlay.batchDraw();
}

function point() {
  const p = stage.getPointerPosition();
  return p && {x: p.x / zoom(), y: p.y / zoom()};
}

const guides = new Konva.Group({listening: false});
function startDrag(e) {
  if (!selected.has(e.id)) selectId(e.id);
  const moving = editable().filter(layer => stageNodes.has(layer.id));
  drag = {e, moving, dx: 0, dy: 0};
  transformer.nodes(moving.map(layer => stageNodes.get(layer.id)));
  renderLayers();
  renderProperties();
}
function moveDrag(e) {
  if (!drag) return;
  const {moving} = drag, node = stageNodes.get(e.id);
  const minX = Math.min(...moving.map(a => a.x)), minY = Math.min(...moving.map(a => a.y));
  const maxX = Math.max(...moving.map(a => a.x + a.w)), maxY = Math.max(...moving.map(a => a.y + a.h));
  let dx = snap(node.x()) - e.x, dy = snap(node.y()) - e.y;
  guides.remove();
  guides.destroyChildren();
  if ($('guides').checked) {
    const other = elements().filter(a => a.visible !== false && !moving.includes(a));
    const fit = (positions, targets, change) => {
      let best = null;
      for (const target of targets) for (const p of positions) {
        const delta = target - (p + change);
        if (Math.abs(delta) <= 3 && (!best || Math.abs(delta) < Math.abs(best.delta))) best = {delta, target};
      }
      return best;
    };
    const x = fit([minX, (minX + maxX) / 2, maxX], [0, width / 2, width, ...other.flatMap(a => [a.x, a.x+a.w/2, a.x+a.w])], dx);
    const y = fit([minY, (minY + maxY) / 2, maxY], [0, height / 2, height, ...other.flatMap(a => [a.y, a.y+a.h/2, a.y+a.h])], dy);
    if (x) { dx += x.delta; guides.add(new Konva.Line({points:[x.target,0,x.target,height],stroke:'#c99547',strokeWidth:0.75})); }
    if (y) { dy += y.delta; guides.add(new Konva.Line({points:[0,y.target,width,y.target],stroke:'#c99547',strokeWidth:0.75})); }
    overlay.add(guides);
  }
  drag.dx = clamp(Math.round(dx), -minX, width - maxX);
  drag.dy = clamp(Math.round(dy), -minY, height - maxY);
  for (const a of moving) stageNodes.get(a.id).position({x: a.x + drag.dx, y: a.y + drag.dy});
  overlay.batchDraw();
}
function endDrag() {
  const move = drag;
  drag = null;
  guides.remove();
  if (!move) return;
  mutate(() => {
    for (const e of move.moving) {
      e.x += move.dx;
      e.y += move.dy;
    }
  });
}
transformer.on('transformend', () => mutate(() => {
  for (const e of editable()) {
    const node = stageNodes.get(e.id);
    if (!node) continue;
    e.x = clamp(snap(node.x()), 0, width - 1);
    e.y = clamp(snap(node.y()), 0, height - 1);
    e.w = clamp(snap(e.w * node.scaleX()), 1, width - e.x);
    e.h = clamp(snap(e.h * node.scaleY()), 1, height - e.y);
  }
}));

function actionAt(p, include = () => true) {
  return [...elements()].reverse().find(e => (e.action || e.longAction) && include(e) && shown(e, screen) && enabled(e, screen) && within(p, bounds(e)));
}
function simulate(e, relative, held) {
  const target = invoke(e, screen, relative, held);
  syncSimulation();
  if (target !== screen) changeScreen(target);
  else draw();
}
stage.on('mousedown touchstart', event => {
  if (busy || (event.evt.button !== undefined && event.evt.button !== 0)) return;
  const p = point();
  if (!p) return;
  if (preview) {
    const e = actionAt(p);
    const target = contact = {id: e?.id, start: p, at: performance.now(), y:p.y,
      travel:e?.action==='parameter.adjust' ? sim.values[e.arg ?? 0] : 0,
      swipe: actionAt(p, a => ['preset.swipe','preset.header_swipe'].includes(a.action))};
    if (e?.longAction) target.timer = setTimeout(() => {
      if (contact !== target || target.dragged) return;
      target.consumed = true;
      simulate({...e, action:e.longAction, arg:e.longArg}, 0, performance.now() - target.at);
    }, project.pedalboard?.holdMs ?? 600);
    if (e?.action === 'settings.brightness') simulate(e, clamp((p.x - e.x) / Math.max(1, e.w - 1), 0, 1));
    else draw();
    return;
  }
  if (event.target.name() !== 'background' && event.target !== stage && !event.evt.altKey) return;
  if (event.evt.altKey) event.target.stopDrag();
  const rect = new Konva.Rect({x:p.x,y:p.y,width:0,height:0,fill:'#c9954733',stroke:'#c99547',strokeWidth:0.7,listening:false});
  overlay.add(rect);
  marquee = {start: p, rect, multi: event.evt.shiftKey || event.evt.ctrlKey || event.evt.metaKey};
});
stage.on('mousemove touchmove', () => {
  const p = point();
  if (!p) return;
  if (preview && contact) {
    const e = elements().find(e => e.id === contact.id);
    if (Math.max(Math.abs(p.x-contact.start.x),Math.abs(p.y-contact.start.y)) >= 14) contact.dragged = true;
    if (e?.action === 'parameter.adjust' && !contact.consumed) {
      const travel = contact.y-p.y;
      if (Math.abs(travel)>=2) {
        contact.travel=clamp(contact.travel+travel*(Math.abs(p.x-contact.start.x)>18 ? .0015 : .008),0,1);
        contact.y=p.y;
        simulate(e, contact.travel);
      }
    } else if (e?.action === 'settings.brightness' && !contact.consumed)
      simulate(e, clamp((p.x - e.x) / Math.max(1, e.w - 1), 0, 1));
    return;
  }
  if (!marquee) return;
  const s = marquee.start;
  marquee.rect.setAttrs({x: Math.min(s.x,p.x),y: Math.min(s.y,p.y),width: Math.abs(s.x-p.x),height: Math.abs(s.y-p.y)});
});
stage.on('mouseup touchend', () => {
  const p = point();
  if (preview && contact) {
    const touch = contact;
    contact = null;
    clearTimeout(touch.timer);
    if (touch.consumed) return draw();
    const e = actionAt(touch.start, a => a.id === touch.id);
    const dy = p ? p.y - touch.start.y : 0, dx = p ? p.x - touch.start.x : 0;
    const held = performance.now() - touch.at;
    if (touch.swipe?.action === 'preset.swipe' && Math.abs(dy) >= 18)
      simulate(touch.swipe, Math.trunc(-dy / 20) || -Math.sign(dy));
    else if (touch.swipe?.action === 'preset.header_swipe' && Math.abs(dx) >= 30 && Math.abs(dx) > 2*Math.abs(dy))
      simulate(touch.swipe, dx);
    else if (e && !touch.dragged && !trackActions.has(e.action)) {
      if (e.longAction && held >= (project.pedalboard?.holdMs ?? 600))
        simulate({...e, action:e.longAction, arg:e.longArg}, 0, held);
      else if (e.action) simulate(e, e.action==='parameter.step' ? clamp((touch.start.x-e.x)/e.w,0,1) : 0, held);
      else draw();
    }
    else if (screen === 'Calibrate' && ++sim.calibrate >= 4) changeScreen('Settings');
    else draw();
    return;
  }
  if (!marquee || !p) return;
  const {rect, multi} = marquee;
  const [x,y,w,h] = [rect.x(),rect.y(),rect.width(),rect.height()];
  rect.destroy();
  if (!multi) selected.clear();
  if (w >= 2 && h >= 2) {
    for (const e of elements()) {
      if (shown(e, screen) && e.x < x+w && e.x+e.w > x && e.y < y+h && e.y+e.h > y) selected.add(e.id);
    }
  }
  requestAnimationFrame(() => { marquee = null; render(); });
});
stage.on('mouseleave touchcancel', () => {
  if (contact) { clearTimeout(contact.timer); contact = null; draw(); }
  if (marquee) { marquee.rect.destroy(); marquee = null; overlay.batchDraw(); }
});

function align(axis, side) {
  const group = editable();
  if (group.length < 2) return;
  const dim = axis === 'x' ? 'w' : 'h';
  const low = Math.min(...group.map(e => e[axis])), high = Math.max(...group.map(e => e[axis] + e[dim]));
  mutate(() => group.forEach(e => {
    e[axis] = side === 'start' ? low : side === 'end' ? high - e[dim] : Math.round((low + high - e[dim]) / 2);
  }));
}
function distribute(axis) {
  const group = editable().sort((a,b) => a[axis] - b[axis]);
  if (group.length < 3) return;
  const dim = axis === 'x' ? 'w' : 'h';
  const gap = (group.at(-1)[axis] + group.at(-1)[dim] - group[0][axis] - group.reduce((n,e) => n + e[dim], 0)) / (group.length - 1);
  mutate(() => {
    let edge = group[0][axis];
    for (const e of group) {
      e[axis] = clamp(Math.round(edge), 0, (axis === 'x' ? width : height) - e[dim]);
      edge += e[dim] + gap;
    }
  });
}
function layerMove(up) {
  const list = elements();
  mutate(() => {
    for (let i = up ? list.length - 2 : 1; up ? i >= 0 : i < list.length; i += up ? -1 : 1) {
      const j = i + (up ? 1 : -1);
      if (selected.has(list[i].id) && !list[i].locked && !selected.has(list[j].id) && !isCalibration(list[j])) {
        [list[i],list[j]] = [list[j],list[i]];
      }
    }
  });
}
function copy() {
  clipboard = structuredClone(picked().filter(e => !isCalibration(e)));
  if (clipboard.length) status(`${clipboard.length} camada(s) copiada(s).`);
}
function paste() {
  if (!clipboard.length) return;
  if (elements().length + clipboard.length > 160) return status('O ecrã já atingiu o limite de camadas.', true);
  mutate(() => {
    selected.clear();
    for (const source of clipboard) {
      const e = structuredClone(source);
      e.id = temporaryId(e.id);
      e.x = Math.min(width - e.w, e.x + 5);
      e.y = Math.min(height - e.h, e.y + 5);
      if (screen === 'Calibrate') delete e.touch;
      if (e.touch) {
        e.touch[0] = Math.min(width - e.touch[2], e.touch[0] + e.x - source.x);
        e.touch[1] = Math.min(height - e.touch[3], e.touch[1] + e.y - source.y);
      }
      for (const [action,arg] of [['action','arg'],['longAction','longArg']])
        if (e[action] && !contract.actions[e[action]]?.[screen]?.includes(e[arg] ?? 0)) { delete e[action]; delete e[arg]; }
      if (e.asset && !project.assets[e.asset]) { delete e.asset; delete e.crop; }
      if (e.variants) for (const [key,id] of Object.entries(e.variants))
        if (!project.assets[id]) delete e.variants[key];
      elements().push(e);
      selected.add(e.id);
    }
  });
}
function remove() { mutate(() => { project.screens[screen] = elements().filter(e => !selected.has(e.id) || e.locked); selected.clear(); }); }

function usage() {
  const part = buildMetrics?.partition;
  const fraction = part && (100 * buildMetrics.binary / part).toFixed(1);
  $('usage').textContent = [
    stats && `Recursos: ${bytes(stats.bytes)}`,
    part && `Última compilação: Flash ${bytes(buildMetrics.flash)} · binário ${bytes(buildMetrics.binary)} / ${bytes(part)} (${fraction}%) · RAM estática ${bytes(buildMetrics.ram)}`
  ].filter(Boolean).join(' · ');
}

function scheduleStats() {
  clearTimeout(timer);
  const run = ++resourceRun;
  timer = setTimeout(async () => {
    try {
      const result = await api('assets', {project, env: $('env').value});
      if (run !== resourceRun) return;
      stats = result;
      imageCache.clear();
      usage();
      if (!drag && !marquee && !transformer.isTransforming()) draw();
      if (!$('properties').contains(document.activeElement)) renderProperties();
    } catch (error) {
      if (run === resourceRun && !busy) status(error.message, true);
    }
  }, 350);
}

function syncButtons() {
  $('undo').disabled = busy || !undo.length;
  $('redo').disabled = busy || !redo.length;
  for (const id of ['open','save','export','build','preview','env','import','add']) $(id).disabled = busy;
  $('flash').disabled = busy || !confirmedBuild || confirmedBuild.env !== $('env').value || !same(confirmedBuild.project, project);
  for (const id of ['delete','raise','lower','duplicate']) $(id).disabled = busy || !editable().length;
}

function render() {
  for (const page of $('screens').children) page.setAttribute('aria-current', String(page.dataset.screen === screen));
  $('screen-title').textContent = contract.screens[screen];
  $('preview').setAttribute('aria-pressed', String(preview));
  $('grid').checked = project.grid.visible;
  $('grid-size').value = project.grid.size;
  $('snap').checked = project.grid.snap;
  renderLayers();
  renderProperties();
  draw();
  usage();
  syncButtons();
}

function download(name, text, mime) {
  const url = URL.createObjectURL(new Blob([text], {type:mime}));
  const link = el('a', {href:url, download:name});
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
function save() { download('NeoCortex.ui.json', JSON.stringify(project,null,2) + '\n', 'application/json'); }
async function openFile(file) {
  if (!file) return;
  if (file.size > 24 * 1024 * 1024) return status('O ficheiro excede 24 MiB.', true);
  try {
    const candidate = JSON.parse(await file.text());
    await api('assets', {project:candidate});
    mutate(() => { project = withRequiredScreens(candidate); selected.clear(); });
    status(`Aberto: ${file.name}`);
  } catch (error) { status(error.message,true); }
}

async function base64(file) {
  if (file.size > 15 * 1024 * 1024) throw new Error('Cada imagem pode ter até 15 MiB.');
  return await new Promise((resolve,reject) => {
    const reader = new FileReader();
    reader.onload = () => resolve(reader.result.split(',',2)[1]);
    reader.onerror = () => reject(new Error('Falha ao ler a imagem.'));
    reader.readAsDataURL(file);
  });
}
async function importFiles(files, at) {
  const page = screen;
  const accepted = [];
  for (const file of files) {
    try {
      if (accepted.length + project.screens[page].length >= 160) throw new Error('Limite de camadas atingido.');
      const result = await api('import', {name:file.name,data:await base64(file)});
      accepted.push(result);
    } catch (error) { status(`${file.name} · ${error.message}`, true); }
  }
  if (!accepted.length) return;
  if (screen !== page) changeScreen(page);
  mutate(() => {
    selected.clear();
    for (const [i,{id,asset}] of accepted.entries()) {
      project.assets[id] ??= asset;
      const scale = Math.min(1, 150 / asset.w, 120 / asset.h);
      const w = Math.max(1, Math.round(asset.w * scale)), h = Math.max(1, Math.round(asset.h * scale));
      const [x,y] = at ?? [width/2,height/2];
      const e = {id:temporaryId('imagem'),type:'Image',asset:id,
        x:clamp(snap(x-w/2+6*i),0,width-w),y:clamp(snap(y-h/2+6*i),0,height-h),w,h};
      elements().push(e);
      selected.add(e.id);
    }
  });
  if (accepted.length === files.length) status(`${accepted.length} imagem(ns) importada(s).`);
}

async function performBuild(kind) {
  if (busy) return;
  const env = $('env').value, candidate = structuredClone(project);
  confirmedBuild = null;
  busy = true;
  syncButtons();
  status(`A compilar ${env} com PlatformIO…`);
  try {
    const result = await api(kind, {project:candidate,env});
    buildMetrics = result;
    confirmedBuild = {env, project:candidate};
    usage();
    if (kind === 'export') download('DesignerLayout.h', result.header, 'text/x-c++hdr');
    const delta = result.flash - result.baseline;
    status(`${kind === 'export' ? 'Layout exportado e validado' : 'Compilação concluída'} · Flash ${delta >= 0 ? '+' : '−'}${bytes(Math.abs(delta))} face ao firmware de referência.`);
  } catch (error) { status(error.message,true); }
  finally { busy = false; syncButtons(); }
}

async function flash() {
  if ($('flash').disabled) return;
  const env = $('env').value;
  busy = true;
  syncButtons();
  try {
    const {nonce,port} = await api('prepare-flash', {env});
    const dialog = $('flash-dialog'), tick = $('confirm-flash');
    dialog.returnValue = '';
    tick.checked = false;
    $('confirm-upload').disabled = true;
    $('flash-target').textContent = `${env} · ${port}`;
    dialog.showModal();
    await new Promise(resolve => dialog.addEventListener('close', resolve, {once:true}));
    if (dialog.returnValue !== 'upload' || !tick.checked) return;
    status(`A gravar ${env} em ${port}…`);
    await api('flash', {env,nonce,confirm:'Gravar ESP32'});
    status('Firmware gravado no ESP32.');
  } catch (error) { status(error.message,true); }
  finally { busy = false; syncButtons(); }
}

const setPreview = () => {
  if (busy) return;
  preview = !preview;
  contact = null;
  render();
};

const simInputs = {
  'sim-preset':'preset', 'sim-note':'note', 'sim-cents':'cents', 'sim-signal':'signal',
  'sim-ble':'connected','sim-paired':'saved','sim-scanning':'scanning','sim-dirty':'dirty','sim-lock':'locked','sim-effect':'effect',
  'sim-footswitch':'footswitch','sim-capture':'capture','sim-ir':'ir','sim-save':'saveState',
  'sim-tuner-open':'tunerOpen','sim-tuner-mode':'tunerMode','sim-centered':'manualCentered','sim-mute':'muted',
  'sim-frequency':'frequency'
};

function syncSimulation() {
  for (const [id,key] of Object.entries(simInputs)) {
    const input = $(id);
    if (input.type === 'checkbox') input.checked = sim[key];
    else input.value = sim[key];
  }
  $('sim-active').checked = sim.active[sim.effect];
  $('sim-empty').checked = sim.empty[sim.effect];
  sim.layoutRate = project.tuner?.strobeRate ?? 100;
  $('strobe-rate').value = sim.layoutRate;
  $('hold-ms').value = project.pedalboard?.holdMs ?? 600;
  $('budget-kib').value = project.pedalboard?.budgetKiB ?? 150;
  $('cents').textContent = sim.cents > 0 ? `+${sim.cents}` : String(sim.cents);
}
$('sim-note').append(...options(notes.map(note => [note,note])));
$('sim-effect').append(...options(effects.map((effect,i) => [i,effect])));
for (const [id,key] of Object.entries(simInputs)) {
  const control = $(id);
  control.addEventListener(id === 'sim-cents' ? 'input' : 'change', () => {
    if (control.type === 'checkbox') sim[key] = control.checked;
    else if (key === 'preset') sim.preset = clamp(Math.round(control.valueAsNumber || sim.preset),1,64);
    else if (['effect','cents','footswitch','tunerMode','frequency'].includes(key)) sim[key] = Number(control.value);
    else sim[key] = control.value;
    if (key === 'frequency') sim.frequency=clamp(sim.frequency || 440,400,480);
    if (key === 'tunerOpen' || key === 'tunerMode' && sim.tunerOpen)
      changeScreen(sim.tunerOpen ? ['Tuner','TunerStrobe','TunerDigital'][sim.tunerMode] : 'Performance');
    tickTuner(performance.now());
    if (key === 'saveState') sim.savedAt = undefined;
    if (key === 'preset') {
      sim.firstPreset = clamp(sim.preset-3,0,59);
      sim.target = sim.preset;
    }
    syncSimulation();
    draw();
  });
}
$('sim-active').onchange = () => { sim.active[sim.effect] = $('sim-active').checked; draw(); };

$('sim-empty').onchange = () => { sim.empty[sim.effect] = $('sim-empty').checked; draw(); };
for (const [id,key,min,max,defaultValue] of [['hold-ms','holdMs',250,2000,600],['budget-kib','budgetKiB',1,1024,150]]) {
  $(id).onchange = () => mutate(() => {
    project.pedalboard ??= {};
    project.pedalboard[key] = clamp($(id).valueAsNumber || defaultValue,min,max);
  });
}
$('strobe-rate').onchange = () => mutate(() => {
  project.tuner ??= {};
  project.tuner.strobeRate = clamp(Math.round($('strobe-rate').valueAsNumber || 100),25,200);
  sim.layoutRate = project.tuner.strobeRate;
});
setInterval(() => {
  if (['Tuner','TunerStrobe','TunerDigital'].includes(screen)) {
    tickTuner(performance.now());
    drawing.batchDraw();
  }
}, 33);
setInterval(() => {
  if (sim.savedAt && performance.now() - sim.savedAt >= 1000) {
    sim.saveState = 'auto'; sim.savedAt = undefined; syncSimulation(); draw();
  } else if (sim.dirty && sim.saveState === 'auto' && ['Performance','Confirm','Save'].includes(screen))
    drawing.batchDraw();
}, 50);

function openLibrary(target = null) {
  const family = target && reading(target.binding, target.index ?? 0, screen).text;
  const variant = family && target.variants?.[family];
  $('asset-library-mode').textContent = target ? `Substituir imagem de ${target.id}${variant ? ' · ' + family : ''}` :
    'Seleciona uma imagem para a inserir no ecrã.';
  const grid = $('asset-grid');
  grid.replaceChildren();
  for (const [id,asset] of Object.entries(project.assets)) {
    const choice = button(asset.name, asset.name, () => {
      mutate(() => {
        if (target) {
          if (variant) target.variants[family] = id;
          else { target.asset = id; delete target.crop; }
        }
        else {
          const scale = Math.min(1, 125/asset.w, 82/asset.h);
          const w = Math.round(asset.w * scale);
          const h = Math.round(asset.h * scale);
          const e = {id:temporaryId('imagem'),type:'Image',asset:id,x:10,y:62,w:Math.max(1,w),h:Math.max(1,h)};
          elements().push(e); selectId(e.id);
        }
      });
      $('assets-dialog').close();
    });
    choice.prepend(el('img',{src:`data:image/png;base64,${asset.png}`,alt:'',loading:'lazy'}));
    grid.append(choice);
  }
  $('assets-dialog').showModal();
}
$('asset-library').onclick = () => openLibrary();

const screenOrder = Object.keys(contract.screens);
for (const id of screenOrder) {
  const title = contract.screens[id];
  const page = button(title,title,() => changeScreen(id));
  page.dataset.screen = id;
  $('screens').append(page);
}
$('element-type').append(...options(Object.entries(contract.types)));
$('env').append(...options(session.envs.map(env => [env,env])));
$('env').onchange = () => { syncButtons(); scheduleStats(); };
$('zoom').onchange = draw;
$('grid').onchange = () => mutate(() => { project.grid.visible = $('grid').checked; });
$('grid-size').onchange = () => mutate(() => { project.grid.size = clamp(Math.round($('grid-size').valueAsNumber || 8),2,64); });
$('snap').onchange = () => mutate(() => { project.grid.snap = $('snap').checked; });
$('touch-zones').onchange = draw;
$('add').onclick = () => {
  if (elements().length >= 160) return status('Limite de camadas atingido.',true);
  mutate(() => { const e = addElement($('element-type').value); elements().push(e); selectId(e.id); });
};
$('open').onclick = () => $('project-file').click();
$('save').onclick = save;
$('undo').onclick = () => restore(undo,redo);
$('redo').onclick = () => restore(redo,undo);
$('preview').onclick = setPreview;
$('import').onclick = () => $('image-file').click();
$('flash').onclick = flash;
$('export').onclick = () => performBuild('export');
$('build').onclick = () => performBuild('build');
$('delete').onclick = remove;
$('duplicate').onclick = () => { copy(); paste(); };
$('raise').onclick = () => layerMove(true);
$('lower').onclick = () => layerMove(false);
$('show-log').onclick = () => $('log-dialog').showModal();
$('help').onclick = () => $('help-dialog').showModal();
$('confirm-flash').onchange = () => { $('confirm-upload').disabled = !$('confirm-flash').checked; };
$('project-file').onchange = event => {
  openFile(event.target.files[0]);
  event.target.value = '';
};
$('image-file').onchange = event => {
  importFiles(Array.from(event.target.files));
  event.target.value = '';
};

const viewport = $('viewport');
viewport.addEventListener('dragover', event => { event.preventDefault(); if (!busy) viewport.classList.add('drop'); });
viewport.addEventListener('dragleave', () => viewport.classList.remove('drop'));
viewport.addEventListener('drop', event => {
  event.preventDefault();
  viewport.classList.remove('drop');
  if (busy || !event.dataTransfer.files.length) return;
  const rect = $('stage').getBoundingClientRect();
  const at = [(event.clientX - rect.x) / zoom(), (event.clientY - rect.y) / zoom()];
  importFiles(Array.from(event.dataTransfer.files), at);
});
window.addEventListener('keydown', event => {
  if (busy || event.target.matches('input, select, textarea, [contenteditable]') || document.querySelector('dialog[open]')) return;
  const key = event.key.toLowerCase(), mod = event.ctrlKey || event.metaKey;
  const keys = {
    o:() => $('project-file').click(), s:save, z:() => event.shiftKey ? restore(redo,undo) : restore(undo,redo),
    y:() => restore(redo,undo), c:copy, v:paste, d:() => { copy(); paste(); },
    a:() => { selected = new Set(elements().filter(e => e.visible !== false).map(e => e.id)); render(); }
  };
  if (mod && hasOwn(keys,key)) { event.preventDefault(); keys[key](); return; }
  if (key === 'p') setPreview();
  if (key === 'escape') { selected.clear(); render(); }
  if (preview || !editable().length) return;
  if (key === 'delete' || key === 'backspace') { event.preventDefault(); remove(); }
  const axes = {arrowleft:[-1,0],arrowright:[1,0],arrowup:[0,-1],arrowdown:[0,1]};
  if (key in axes) {
    event.preventDefault();
    const [dx,dy] = axes[key].map(n => n * (event.shiftKey ? 10 : 1));
    mutate(() => {
      const group = editable();
      const x = clamp(dx,-Math.min(...group.map(e => e.x)),width-Math.max(...group.map(e => e.x+e.w)));
      const y = clamp(dy,-Math.min(...group.map(e => e.y)),height-Math.max(...group.map(e => e.y+e.h)));
      for (const e of group) { e.x += x; e.y += y; }
    });
  }
});
syncSimulation();
render();
scheduleStats();
status(current ? 'Projeto exportado recuperado.' : 'Layout original carregado.');
