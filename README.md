# NeoCortex v0.2

Controlador autónomo para o Neural DSP Nano Cortex, no ESP32 CYD. O firmware mostra o preset activo em Performance e acompanha o modo de afinação do Nano. O ponto de recuperação anterior à v0.2 está na tag local `checkpoint-v0.1`.

## Compilar e gravar

```sh
pio run
pio run -e cyd-st7789 -t upload
pio device monitor -p /dev/ttyUSB0 -b 115200 --eol LF --echo --filter send_on_enter
```

O perfil padrão é `cyd-st7789`, com rotação horizontal 320 × 240, ordem BGR, inversão desligada e SPI a 40 MHz. O perfil alternativo `cyd-ili9341` compila para placas com esse controlador. O CYD deste projecto devolveu o ID SPI `81 81 B3`. O XPT2046 usa o seu barramento separado com CLK 25, MOSI 32, MISO 39, CS 33 e IRQ 36. [Perfil CYD2USB](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/DisplayConfig/CYD2USB/User_Setup.h) · [Pinos do CYD](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/PINS.md)

## Utilização

1. **Primeiro toque.** Mantém o ecrã premido durante um segundo, larga e toca nas quatro cruzes pela ordem apresentada. A calibração fica guardada no CYD. Também podes iniciá-la em Settings ou pelo monitor com `calibrate`.
2. **Stage Lock.** Arranca ligado. Toca no cabeçalho para abrir Settings. Mantém o botão Stage Lock premido para desbloquear. Um toque no botão volta a bloquear. O lock impede que o CYD mude presets, active o afinador, altere parâmetros ou grave. A leitura BLE e os comandos efectuados no próprio Nano continuam activos.
3. **Performance.** Toca no cartão para abrir o browser de 64 posições. Desliza verticalmente ou usa UP/DOWN. PREV/NEXT percorrem as posições em círculo. O banco indicado é o banco de captures reportado pelo Nano. A cadeia segue PRE1, PRE2, Capture, Cabinet, POST1, POST2 e POST3.
4. **Tuner.** A entrada e saída físicas abrem e fecham automaticamente o ecrã do afinador. Com o Stage Lock desbloqueado, TUNER pede a entrada com mute desligado. EXIT fecha o afinador. Um toque na frequência acrescenta 1 Hz e uma pressão longa retira 1 Hz. MUTE alterna o estado reportado. Durante o silêncio a última nota expira após 750 ms e aparece SEM SINAL.
5. **Editor.** Em EDIT, toca numa fila para alternar o bypass. Mantém a fila de um modelo activo premida para abrir os parâmetros. MORE percorre grupos de três. CANCEL envia os valores lidos ao abrir o editor. BACK regressa à cadeia com as alterações em memória no Nano. Alguns slots desligados exigem activação antes de o Nano devolver os seus parâmetros. Capture/Cabinet só podem ser reactivados pelo CYD depois de o selector dessa posição ter sido recebido no mesmo preset.
6. **Gravação.** Em SAVE, confirma o destino. Para SAVE AS, escolhe outro slot e escreve um nome único. Para RENAME, escreve o novo nome. O teclado do CYD aceita caracteres ASCII. O objectivo do CANCEL no ecrã de confirmação é sair antes de enviar a operação. Cada gravação ou substituição exige uma confirmação explícita.
7. **Settings.** O cabeçalho abre os controlos de reconexão, brilho, Stage Lock, calibração e diagnóstico. O brilho fica guardado no CYD. O diagnóstico série aceita `status`, `state`, `lcdid`, `touch`, `calibrate` e `trace on/off`.

## Comunicação e confirmação

- No arranque, o CYD subscreve C305 e pede o catálogo através de StateRequest (1). Usa StateResponse (2) para obter os nomes, o preset e os dados da cadeia. Um estado maior do que o limite de remontagem de 24 KiB é descartado.
- As mensagens 29/30 sincronizam selecções iniciadas no Nano ou no CYD. A tarefa BLE gere descoberta, GATT e reconexão em segundo plano. As escritas são bloqueadas pelo Stage Lock e por mudanças de contexto do preset.
- As mensagens 127/128 controlam a apresentação do afinador original. A curva do indicador usa o desvio recebido. A nota deixa de estar válida quando a notificação vem vazia, quando o modo muda ou quando a ligação cai.
- Os controlos de bypass, edição e leitura usam os formatos das referências. O editor agrega movimentos do mesmo parâmetro e espaça escritas em pelo menos 60 ms, com uma escrita de slider em voo.
- SAVE no slot actual é confirmado por uma leitura posterior do slot activo com as alterações já gravadas. SAVE AS é confirmado pelo nome único devolvido no catálogo do destino. RENAME exige a resposta 112 de sucesso e o novo nome no catálogo. Timeout ou discrepância dão uma operação não confirmada.

Os comandos e a tabela de modelos aproveitam implementações MIT de Dominik Schmidt. O aviso está em [LICENSES/DrD85-MIT.txt](LICENSES/DrD85-MIT.txt).

- [Controlador — nano_link.c](https://github.com/DrD85/nano-cortex-controller/blob/59d9200f3868ba6ce3528459d8d36c9108ccc5b1/main/nano_link.c) · [nano_state.c](https://github.com/DrD85/nano-cortex-controller/blob/59d9200f3868ba6ce3528459d8d36c9108ccc5b1/main/nano_state.c) · [modelos](https://github.com/DrD85/nano-cortex-controller/blob/59d9200f3868ba6ce3528459d8d36c9108ccc5b1/main/fx_models.c)
- [Editor — index.html](https://github.com/DrD85/nano-cortex-editor/blob/6a9b5719226c38aaebd8671272c2baf9525871d5/index.html)

## Ensaio físico

Com Stage Lock ligado e o Cortex Cloud desligado, confirma no CYD o preset activo, o catálogo e a cadeia. Muda o preset no próprio Nano, abre o afinador, toca uma nota, espera que desapareça e sai do afinador. Para testar o touch, calibra e verifica se o browser e Settings respondem. Os testes de bypass, sliders, SAVE, SAVE AS e RENAME exigem desbloqueio explícito e um preset que o utilizador aceite alterar ou substituir.
