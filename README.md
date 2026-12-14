# Snake 16x4 — Arduino Uno + LCD Keypad Shield

Jogo da Cobrinha feito para o **Arduino Uno** com o **LCD Keypad Shield (16x2)** encaixado diretamente em cima (zero fios!).

## Como funciona na tela 16x2?
O display possui 16 colunas por 2 linhas de caracteres (`5x8` pixels cada). O jogo usa **7 caracteres customizados na memória CGRAM** do LCD para dividir cada caractere em metade superior e metade inferior, criando um tabuleiro real de **16×4 células** quase quadradas.

## Montagem Física
1. Com o Arduino desligado da USB, alinhe todos os pinos do **LCD Keypad Shield** em cima do **Arduino Uno** e encaixe até o fim:
   - O conector USB do Uno fica do mesmo lado dos botões `LEFT` / `SELECT` (canto inferior esquerdo com o LCD virado para você).
2. Conecte o cabo USB do Arduino Uno no computador.
3. *(Dica)* Se a tela acender mas não aparecer texto (ou aparecerem blocos sólidos demais), gire devagar o pequeno **parafuso dourado do trimpot azul** no canto superior esquerdo do Shield com uma chavinha para ajustar o contraste!

## Controles
- **No Menu:**
  - `LEFT` / `RIGHT`: Alterna entre modo **`<LIVRE>`** (atravessa as bordas) e **`<PAREDE>`** (bate nas bordas).
  - `SELECT` (ou `UP`/`DOWN`): Inicia a partida.
  - O ícone de troféu mostra o **recorde salvo na memória EEPROM** do Arduino (não apaga ao desligar!).
- **Durante o Jogo:**
  - `UP`, `DOWN`, `LEFT`, `RIGHT`: Move a cobrinha (com fila de comandos para curvas rápidas).
  - `SELECT`: Pausa / despausa a partida.
- **Pelo PC (Opcional - Serial 115200 baud):**
  - `W`, `A`, `S`, `D` para mover e `Espaço`/`Enter` para iniciar ou pausar.

## Comandos Rápidos
```bash
make build    # Compila o código
make ports    # Lista portas USB detectadas
make upload   # Compila e grava no Arduino Uno conectado
make monitor  # Abre o monitor serial (115200 baud)
```
