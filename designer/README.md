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
