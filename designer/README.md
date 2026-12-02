# NEO UI DESIGNER v1.0

Editor visual do painel NeoCortex para o ESP32 CYD, em 320 × 240.

## Iniciar

```sh
./start-designer.sh
```

Abre [o editor local](http://127.0.0.1:18321/). Para escolher outra porta, passa `--port N` ao script. A primeira execução instala Konva em `designer/node_modules` e Pillow em `designer/.venv`. São necessários Node.js com npm, Python com venv, PlatformIO para compilar e gravar e `rsvg-convert` para importar SVG. A aplicação funciona em loopback e serve todos os recursos localmente.

## Editar e simular

- Escolhe um ecrã, adiciona elementos e edita as propriedades na barra lateral. Usa Shift + clique ou arrasta sobre o fundo para selecionar várias camadas. Alt + arrastar também inicia uma seleção por área. As guias alinham as arestas e os centros de camadas próximas.
- Usa **Toque** para ver as áreas interativas. Uma camada pode ter uma área própria, independente dos limites visuais. Nas barras com ação de ajuste, a área de toque inicia o gesto e a largura visual define o intervalo.
- Arrasta PNG, JPEG, WebP ou SVG sobre o canvas, ou usa **Importar imagem**. O inspector tem uma vista sobre fundo quadriculado, recorte por arrasto ou coordenadas, quatro formatos de saída e estimativa de bytes. Os recursos finais iguais são deduplicados, incluindo entre ecrãs.
- **Preview** executa as ações no simulador do browser. Podes mudar o preset, a nota, os cents, a ligação BLE, a ativação dos efeitos e o estado de alterações por gravar. Na Signal Chain, um toque alterna um efeito e um toque prolongado num efeito ativo abre o Parameter Editor.
- O editor inclui os oito ecrãs principais, a confirmação, os dois teclados e a calibração. Os alvos da calibração mantêm as coordenadas físicas usadas pela transformação de toque. Podem ser estilizados.

Os bindings leem o estado que o firmware já publica. Os índices dos efeitos, linhas de listas e parâmetros começam em zero. `tuner.frequency` representa a referência de afinação reportada pelo Nano Cortex. `effect.parameter.value` fornece o valor formatado e `effect.parameter.position` fornece a posição normalizada da barra. As ações disponíveis em cada ecrã seguem as rotas do controlador existente, incluindo Stage Lock, toque prolongado e confirmação de gravação do preset.

## Aplicar ao ESP32

1. **Save** descarrega o projeto JSON com os recursos de origem. **Open** valida e reabre o ficheiro.
2. **Export** valida e compila o projeto no ambiente selecionado. Se passar, atualiza `include/generated/DesignerLayout.h` e descarrega uma cópia. O header contém layouts, cores RGB565, recursos, bindings e áreas de toque. O código manual do renderer e do controlador fica em `src/`.
3. **Build** aplica a mesma validação e compila com `pio run -e AMBIENTE`. O rodapé mostra o tamanho do binário, a partição de aplicação, a Flash e a RAM estática. Uma falha repõe o header anterior.
4. **Flash** exige uma compilação válida do projeto e uma confirmação explícita. O backend executa `pio run -e AMBIENTE -t upload` na porta configurada em `platformio.ini`.

O renderer usa blocos de 80 × 24. Um bloco RGB565 usa 3 840 B de píxeis e é reutilizado para todas as regiões alteradas. Os recursos são lidos de PROGMEM durante a composição. A saída suporta RGB565, 1 bit e paletas de 4 e 8 bits. A transparência usa máscara binária ou cor-chave. No formato monocromático, a seleção de cor-chave é convertida em máscara para preservar as duas cores visíveis. A estimativa de recursos inclui píxeis, paletas e máscaras deduplicados. O tamanho real compilado também inclui metadados, código e alinhamento.

O comando série `status`, a 115200 baud, mostra heap livre (`heap`), o mínimo observado (`min`) e o maior bloco livre de memória alocável em bytes (`largest`).

## Medições da integração

Checkpoint Git `neo-ui-designer-v1-checkpoint` em `abe0c7a`. Valores em bytes com o layout de referência, sem imagens adicionadas.

| Ambiente | Flash PlatformIO antes | Flash PlatformIO depois | Binário depois | RAM estática antes → depois |
| --- | ---: | ---: | ---: | ---: |
| ST7789 | 728 597 | 766 817 | 773 392 | 73 044 → 73 348 |
| ILI9341 | 728 721 | 766 913 | 773 488 | 73 044 → 73 348 |

A leitura da tabela de partições do ST7789 físico confirmou 1 310 720 B por partição de aplicação. O binário gravado ocupa 59,0% de uma partição. Em Performance, após arranque e com BLE desligado, o heap livre passou de 150 068 B para 164 620 B. O mínimo observado passou de 150 012 B para 164 564 B. O maior bloco depois da integração foi de 110 580 B. O firmware de referência não expunha essa métrica.

Com a ligação BLE estabelecida, o ST7789 recebeu o número, o nome e o banco do preset ativo do Nano Cortex. Nessa leitura, o heap livre era de 164 608 B e o maior bloco mantinha-se em 110 580 B. A verificação física usou o comando série `status` e a sincronização normal de leitura.

## Pedalboard interativa

O ecrã Performance usa camadas editáveis para o cabeçalho, os nomes da Capture e do IR, o amp, a coluna, os sete slots e o indicador SAVE. Cada ação pode ter um gesto curto e outro prolongado, com uma área independente da imagem. O compilador rejeita sobreposições entre controlos do Performance. O gesto de navegação horizontal usa o cabeçalho e é avaliado separadamente. No Designer, **Toque** mostra as áreas e **Preview** executa os gestos sobre dados simulados.

A ordem do sinal é **PRE1 → PRE2 → CAP → CAB → POST1 → POST2 → POST3**. Os LEDs e o bypass refletem o estado recebido. Os nomes de Capture e IR vêm dos dados do dispositivo. A coluna 4×12 e a cabeça de amplificador são ilustrações genéricas. A seleção de Capture e IR usa os slots carregados no Nano. Ao editar um efeito em bypass, ativa-o primeiro para carregar os parâmetros. A seleção do modelo continua disponível.

O Nano publica as associações 1A, 1B, 2A e 2B e o modo de dois ou quatro presets. As cores predefinidas no Designer são amarelo para A e roxo para B. Quando a associação não pode ser resolvida, o número do preset usa a cor neutra. O antigo campo `BANCO CAP` correspondia ao campo 9 do estado, o banco da Capture, com valor predefinido 1. O firmware ainda usa esse campo para calcular o slot de Capture.

O ícone SAVE reflete o indicador de alterações do dispositivo e reconcilia os valores antes de ocultar uma alteração local revertida. Em Performance, toca no ícone para abrir SAVE, SAVE AS, DISCARD ou CANCEL. O toque prolongado no nome abre também RENAME. SAVE espera uma leitura nova do mesmo preset, após a escrita. SAVE AS confirma o novo nome no catálogo do destino. DISCARD recarrega o preset atual mediante confirmação. Todos os comandos de escrita são sujeitos ao Stage Lock e à associação BLE ativa.

Usa **Biblioteca de imagens** para inserir um recurso ou substituir a imagem da camada selecionada. Os originais importados ficam no projeto JSON e podem ser descarregados no inspector. O firmware guarda os recursos referenciados pelo layout exportado. O orçamento inicial é 150 KiB e pode ser alterado no Designer. O fade usa blending RGB565 e atualiza apenas o retângulo do ícone. O comando de diagnóstico série `pedalboard` mostra os nomes e estados recebidos, a associação de footswitch (0–3 ou -1) e o estado de alterações.

```sh
designer/.venv/bin/python tools/generate_assets.py
designer/.venv/bin/python designer/compiler.py --asset-report
```

[Inventário gráfico da aplicação](assets/firmware-budget.json) · [Folha de contacto](assets/preview/contact-sheet.png) · [Designer em Performance](screenshots/performance.png) · [Preset modificado](screenshots/performance-modified.png) · [Biblioteca visual](screenshots/asset-library.png)

## Interface unificada v0.4

O layout canónico está em `designer/default.json`. `designer/unified.py` define os ecrãs de referência, com os mesmos bindings, ações e parâmetros geométricos exportados para o firmware. Os tipos Needle, Strobe, Arc, Digits, RotaryKnob e ParameterControl são desenhados por código. Os glifos OFL de Barlow Semi Condensed e Rajdhani são rasterizados para TFT_eSPI por `tools/generate_tft_fonts.py`. O Designer usa os mesmos bitmaps de fonte.

### Footswitch Manager e edição

- **Settings → Footswitches** abre a grelha I-A / II-A e I-B / II-B. O preset carregado e os quatro presets atribuídos são dados independentes. O indicador de posição ativa usa a notificação do Nano. Em modo de dois presets, só as posições I-A e II-A estão disponíveis para alterações.
- A confirmação da atribuição relê o preset ativo e as quatro posições antes de escrever. A operação fica indisponível enquanto houver alterações por gravar, porque o Nano pode recarregar o preset durante a atribuição. O firmware relê a associação para confirmar.
- Os nomes de Capture e IR seguem os seletores ativos e os catálogos de slots. O campo de nome aninhado pode continuar a identificar o recurso guardado anteriormente no preset. Quando muda o seletor e o catálogo não permite identificar o novo nome, o ecrã mostra o identificador confirmado. Uma mudança física ou uma seleção pendente invalida o nome e as respostas anteriores até à sincronização.
- O editor usa arrasto vertical para parâmetros contínuos. Afastar o dedo horizontalmente do ponto inicial reduz a sensibilidade. Valores discretos seguem os degraus do modelo. As opções enumeradas usam setas e os parâmetros com dois estados alternam com um toque. **MORE** percorre grupos de seis. A fila de BLE reúne atualizações intermédias e envia o último valor.

### Afinador

O Nano Cortex continua a fornecer a nota, o desvio, o centro, o modo, o estado MUTE e a referência. A apresentação usa o desvio assinado recebido. Um desvio abaixo de zero desloca o indicador à esquerda. O protocolo pode omitir o campo de desvio quando é zero e o campo de validade nem sempre é consistente. O firmware exige uma nota válida e um desvio finito, respeita o centro explícito quando presente e invalida a apresentação ao perder a leitura ou a ligação. A tolerância e a suavização são apenas gráficas.

**Settings → Tuner** distingue as opções locais das ações **NANO MUTE/LIVE** e **NANO REF**. As definições locais são guardadas na NVS ao escolher uma opção. A referência sobe num toque curto e desce num toque prolongado. O Strobe é uma visualização do desvio reportado pelo Nano.

| Modo | Preview |
| --- | --- |
| NEO Needle | [Desvio negativo](screenshots/neo-needle.png) |
| NEO Strobe | [Desvio positivo](screenshots/neo-strobe.png) |
| NEO Digital | [Centrado](screenshots/neo-digital.png), [sem sinal](screenshots/neo-digital-no-signal.png) |

### Primeiro emparelhamento

Sem uma identidade BLE guardada, o CYD abre o Bluetooth Manager e inicia a procura. O símbolo Bluetooth pulsa enquanto procura; o ecrã indica EXIT + CAPTURE no Nano Cortex. A ligação continua a exigir seleção manual do dispositivo. No simulador, desmarca **Nano associado** e marca **À procura** para pré-visualizar este estado.

[Performance](screenshots/unified-performance.png) · [Footswitch Manager](screenshots/footswitch-manager.png) · [Editor FX](screenshots/fx-editor.png) · [Editor Capture](screenshots/capture-editor.png) · [Editor IR](screenshots/cabinet-editor.png)

### Compilação e medições

| Métrica ST7789 | v0.3 | v0.4 |
| --- | ---: | ---: |
| Flash PlatformIO | 913 449 B | 979 005 B |
| Binário gravável | 920 032 B | 985 584 B |
| Limite de aplicação | 1 310 720 B | 1 310 720 B |
| RAM estática | 78 236 B | 78 388 B |
| Heap livre com BLE ligado | 157 836 B | 157 588 B |
| Maior bloco livre | 110 580 B | 110 580 B |

A compilação ILI9341 ocupa 979 081 B de Flash de aplicação e 78 388 B de RAM estática. Os recursos raster exportados ocupam 139 354 B dos 153 600 B do orçamento gráfico. O inventário inclui o tamanho individual de cada imagem incorporada.

O comando série `tuner stats` imprime o total de frames do afinador, o pior tempo observado de renderização, o intervalo mais recente entre amostras e a latência máxima entre a notificação recebida e o fim da chamada de renderização. Estes valores não incluem a aquisição de áudio anterior à notificação nem uma medição óptica do LCD. `status` e `pedalboard` leem a memória e o estado atual sem escrever no Nano.

O diagnóstico série `footswitches` mostra o modo, o preset carregado, a posição ativa reportada e a tabela I-A, I-B, II-A, II-B. Quando o estado tem duas atribuições para o mesmo preset e não inclui uma posição ativa, o cabeçalho permanece neutro.

### Validação desta versão

A imagem ST7789 foi gravada por `/dev/ttyUSB0` com verificação de hash. O CYD arrancou a 240 MHz, identificou o ST7789 a 320 × 240 e voltou a ligar-se ao Nano previamente associado. O diagnóstico confirmou as quatro atribuições em 4-Preset Mode, acompanhou mudanças do preset e dos seletores e registou o regresso ao estado limpo ao repor os seletores. O nome da Capture carregada mudou sem gravar o preset.

Os testes nativos com dados de protocolo validaram a codificação da atribuição, os seletores, a resolução de nomes, o desvio assinado, as leituras inválidas e a paragem visual do Strobe. O ensaio do Designer validou navegação, confirmação simulada de atribuição, arrasto de um knob, os três modos, a imobilização quando centrado e a perda de sinal. Os testes automáticos em hardware usaram diagnósticos de leitura e a sincronização BLE normal.

O ensaio com sinal de instrumento, a comparação visual dos quatro LEDs, a medição de FPS/latência no LCD com sinal e a escrita persistente de atribuições em hardware continuam por validar.
