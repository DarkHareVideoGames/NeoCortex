# NeoCortex — Fase 01

Controlador para ESP32 CYD que escuta as notificações BLE do afinador do Nano Cortex. O ecrã apresenta a nota e o desvio recebidos. Apaga a leitura ao fim de 750 ms sem uma amostra válida, quando a nota vem vazia, ao mudar de preset e ao perder a ligação. A referência e o mute ficam em branco até o Nano reportar o estado nesta ligação. O indicador MUTE mostra a opção de mute do afinador comunicada pelo Nano. A saída da guitarra deve ser verificada durante o ensaio físico.

Em Performance Mode, o CYD mostra o número e o nome do preset activo. Ao abrir o afinador no Nano, o CYD muda para o ecrã de afinação e mantém-no visível durante o silêncio. Ao sair do afinador, regressa ao preset. O Nano continua a controlar a selecção do modo.

## Compilar e gravar

```sh
pio run
pio run -e cyd-st7789 -t upload
pio device monitor -p /dev/ttyUSB0 -b 115200 --eol LF --echo --filter send_on_enter
```

O perfil padrão é `cyd-st7789`, com rotação horizontal 320 × 240, ordem BGR, inversão desligada e SPI a 40 MHz. Para um CYD ILI9341, compilar e gravar com `pio run -e cyd-ili9341 -t upload`. O XPT2046 fica sem uso nesta fase. Os pinos seguem o [perfil CYD2USB do projecto ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/DisplayConfig/CYD2USB/User_Setup.h).

No monitor, `lcd` apresenta durante cinco segundos uma moldura branca e quatro quadrados (vermelho, verde, azul, branco). `lcdid` volta a ler os registos 04 e D3 pelo SPI. Este CYD devolveu a assinatura `81 81 B3`, documentada para a variante ST7789. Confirmar também a orientação e as cores no ecrã. [Ficha técnica ST7789V, leitura SPI](https://dl.espressif.com/dl/schematics/ST7789V_SPEC_V1.0.pdf#page=58) · [Leituras no CYD ST7789](https://github.com/ShanukJ/cyd-starlink/blob/main/docs/hardware/esp32-2432s028-st7789.md)

## Protocolo BLE

- Descoberta por nome ou pelos serviços A002/A003, no formato curto ou no formato completo da base Bluetooth. O firmware procura C304/C305 no mesmo serviço, subscreve C305 e tenta restabelecer a ligação automaticamente após uma quebra.
- O enquadramento usa dois bytes de cabeçalho, payload Protobuf e um tipo de mensagem de 32 bits em little-endian no fim. O receptor limita a remontagem a 24 KiB para acomodar a lista de presets e as mensagens curtas.
- **1 → 2** — após subscrever C305, o CYD pede o estado para obter o índice activo (campo 13) e os nomes dos presets (18, registos com o nome no campo 1). O comando `state` repete esta leitura. Os nomes são guardados em RAM durante a ligação.
- **127** — campos 4 `tunerMode`, 5 `baseFrequency` (float32, Hz), 6 `liveTuner`, 7 `muted`. O valor `-1` no log indica um campo booleano omitido. Quando o Nano anuncia o afinador ligado, o mute omitido equivale a falso, como no controlador de referência.
- **128** — campos 4 nota (texto), 5 desvio em cents (float32 ou float64), 6 `isDeviationValid`, 7 centrado. O editor de referência usa a presença da nota devido à falta de fiabilidade do campo 6. Um desvio zero pode chegar omitido, com a nota presente. O cursor tem escala de −50 a +50, e o valor numérico mantém o desvio recebido.
- **29 → 30** — quando o Nano anuncia uma mudança física de preset, o CYD responde com a confirmação documentada no editor e no controlador. O Nano aguarda esta confirmação para concluir a mudança. O CYD não inicia mudanças nem grava presets.
- A ligação inicial e a reconexão subscrevem notificações e pedem o estado em modo de leitura. As escritas 127 do afinador só são activadas pela porta série.

Implementações MIT de Dominik Schmidt, com o aviso de licença preservado em [LICENSES/DrD85-MIT.txt](LICENSES/DrD85-MIT.txt).

- [Controlador — nano_link.c](https://github.com/DrD85/nano-cortex-controller/blob/59d9200f3868ba6ce3528459d8d36c9108ccc5b1/main/nano_link.c) e [nano_state.c](https://github.com/DrD85/nano-cortex-controller/blob/59d9200f3868ba6ce3528459d8d36c9108ccc5b1/main/nano_state.c)
- [Editor — index.html](https://github.com/DrD85/nano-cortex-editor/blob/6a9b5719226c38aaebd8671272c2baf9525871d5/index.html)

## Ensaio com o Nano Cortex

1. Ligar o Nano em Performance Mode, desligar o Cortex Cloud e aguardar `notificações activas`. Confirmar se o ecrã apresenta o preset correcto. Mudar de preset no Nano e observar `RX 29` e a actualização do nome e número. Para medir a escuta do afinador em Performance Mode, tocar durante 15–30 segundos sem abrir o afinador. Executar `status` antes e depois. `RX128` indica o número de mensagens, `válidas` conta as mensagens descodificadas com nota e `TX` conta as escritas C304.
2. Para um controlo positivo, abrir fisicamente o afinador no Nano com mute desligado e tocar. Observar `RX 127`, `RX 128` e o ecrã. Se apenas chegar 127, registar o resultado passivo e experimentar `tuner 1 0 0` com o afinador já aberto. É a resposta que o editor envia quando o afinador é aberto no Nano, com o mute desligado. `trace on` regista todas as mensagens 128 processadas, com os bytes do corpo. `trace off` volta a registar as primeiras oito, cada 50.ª, erros de descodificação e a primeira amostra após uma mudança de preset.
3. Voltar a Performance Mode entre ensaios. `tunerMode 1`, `liveTuner 0` e `muted 0` exercitam cada campo isoladamente. Verificar o modo no próprio Nano, a saída da guitarra e o contador 128 depois de cada comando. A aceitação GATT confirma a escrita e o comportamento dos campos isolados permanece experimental.
4. Comparar `tuner 1 0 0` e `tuner 1 1 0` em condições iguais, enviando `tuner 0 0 0` entre ensaios. O primeiro inclui `liveTuner=0` e `muted=0` e o segundo é o arranque completo usado pelo editor e pode tirar o Nano de Performance Mode. A referência enviada é a última observada ou 440 Hz por omissão. A resposta ao comando `state` também inclui a referência de afinação e a opção de mute (campos 46 e 63).
5. Se o Nano emitir 128 em Performance Mode, continuar a tocar enquanto se muda de preset fisicamente. O log `PRESET` mede o intervalo entre as notificações 128 antes e depois do 29. Confirmar também se a saída de guitarra se manteve audível. Se a transmissão parar, `status` indica há quanto tempo se aguarda uma nova amostra após o preset.
6. Desligar e voltar a ligar o Nano. Verificar a limpeza da leitura, a nova subscrição, o contador `ligações` e a leitura do preset activo.
