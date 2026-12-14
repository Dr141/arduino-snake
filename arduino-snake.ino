/*
 * SNAKEDUINO 16x4 - Jogo da Cobrinha para Arduino Uno + LCD Keypad Shield (16x2)
 *
 * Truque grafico:
 *   O display 16x2 possui 16 colunas x 2 linhas de caracteres (5x8 pixels cada).
 *   Dividimos cada caractere verticalmente em 2 celulas (topo e base) usando
 *   7 caracteres customizados na CGRAM do controlador HD44780.
 *   Resultado: um tabuleiro real de 16x4 celulas quase quadradas!
 *
 * Controles no LCD Keypad Shield (pino A0):
 *   - UP / DOWN / LEFT / RIGHT : Move a cobrinha
 *   - SELECT (no menu)         : Inicia o jogo
 *   - LEFT / RIGHT (no menu)   : Alterna modo LIVRE (atravessa borda) / PAREDE
 *   - SELECT (durante o jogo)  : Pausa / Continua
 *
 * Controles extras via USB Serial (115200 baud):
 *   - W / A / S / D : Move a cobrinha
 *   - Espaco / Enter: Inicia ou Pausa
 */

#include <LiquidCrystal.h>
#include <EEPROM.h>

// Pinagem padrao do LCD Keypad Shield 1602 (RS, EN, D4, D5, D6, D7)
// Nota: Pino 10 (backlight) fica como INPUT (padrao) para manter a luz acesa
// com seguranca em todas as revisoes de hardware do shield.
LiquidCrystal lcd(8, 9, 4, 5, 6, 7);

const uint8_t PIN_BUTTONS = A0;

// Dimensoes do tabuleiro virtual (16 colunas x 4 sub-linhas)
const uint8_t GRID_W = 16;
const uint8_t GRID_H = 4;
const uint8_t MAX_SNAKE = GRID_W * GRID_H; // 64 segmentos

// Estados possiveis de cada sub-celula
enum CellType : uint8_t {
  CELL_EMPTY = 0,
  CELL_SNAKE = 1,
  CELL_FOOD  = 2
};

// Botoes do shield
enum Button : uint8_t {
  BTN_NONE = 0,
  BTN_RIGHT,
  BTN_UP,
  BTN_DOWN,
  BTN_LEFT,
  BTN_SELECT
};

// Direcoes
enum Dir : uint8_t {
  DIR_RIGHT = 0,
  DIR_UP,
  DIR_LEFT,
  DIR_DOWN
};

// Enderecos da EEPROM para salvar o recorde
const int EEPROM_MAGIC_ADDR = 0;
const int EEPROM_HIGH_WRAP  = 1; // Recorde no modo Livre
const int EEPROM_HIGH_WALL  = 2; // Recorde no modo Parede
const uint8_t EEPROM_MAGIC  = 0x5A;

// Caracteres customizados CGRAM (0..6 para combinacoes topo/base, 7 para icone)
// Topo usa linhas 0..2; Base usa linhas 4..6
byte glyphSnakeTop[8] = {
  0b11110, 0b11110, 0b11110, 0b00000,
  0b00000, 0b00000, 0b00000, 0b00000
};
byte glyphSnakeBot[8] = {
  0b00000, 0b00000, 0b00000, 0b00000,
  0b11110, 0b11110, 0b11110, 0b00000
};
byte glyphSnakeBoth[8] = {
  0b11110, 0b11110, 0b11110, 0b00000,
  0b11110, 0b11110, 0b11110, 0b00000
};
byte glyphFoodTop[8] = {
  0b00100, 0b01010, 0b00100, 0b00000,
  0b00000, 0b00000, 0b00000, 0b00000
};
byte glyphFoodBot[8] = {
  0b00000, 0b00000, 0b00000, 0b00000,
  0b00100, 0b01010, 0b00100, 0b00000
};
byte glyphSnakeTopFoodBot[8] = {
  0b11110, 0b11110, 0b11110, 0b00000,
  0b00100, 0b01010, 0b00100, 0b00000
};
byte glyphFoodTopSnakeBot[8] = {
  0b00100, 0b01010, 0b00100, 0b00000,
  0b11110, 0b11110, 0b11110, 0b00000
};
byte glyphTrophy[8] = {
  0b11111, 0b10101, 0b11111, 0b01110,
  0b00100, 0b00100, 0b01110, 0b00000
};

// Estado do jogo
uint8_t snakeX[MAX_SNAKE];
uint8_t snakeY[MAX_SNAKE];
uint8_t snakeLen = 3;

Dir currentDir = DIR_RIGHT;
Dir queuedDir1 = DIR_RIGHT;
bool hasQueued1 = false;
Dir queuedDir2 = DIR_RIGHT;
bool hasQueued2 = false;

uint8_t foodX = 10;
uint8_t foodY = 2;

bool wallMode = false; // false = atravessa bordas (Livre), true = bate na borda (Parede)
bool inGame = false;
bool isPaused = false;

uint8_t score = 0;
unsigned long lastStepMs = 0;
uint16_t stepDelayMs = 240;

Button lastRawBtn = BTN_NONE;
Button stableBtn = BTN_NONE;
unsigned long lastDebounceMs = 0;

// --- Leitura dos botoes do shield (com histerese e suporte a Serial) ---
Button readRawShieldButton() {
  int adc = analogRead(PIN_BUTTONS);
  if (adc < 60)  return BTN_RIGHT;
  if (adc < 200) return BTN_UP;
  if (adc < 400) return BTN_DOWN;
  if (adc < 600) return BTN_LEFT;
  if (adc < 850) return BTN_SELECT;
  return BTN_NONE;
}

// Retorna um botao apenas no momento em que ele eh pressionado (borda de subida)
Button pollButtonPress() {
  // 1. Checa comandos pela porta USB Serial (opcional)
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == 'w' || c == 'W') return BTN_UP;
    if (c == 's' || c == 'S') return BTN_DOWN;
    if (c == 'a' || c == 'A') return BTN_LEFT;
    if (c == 'd' || c == 'D') return BTN_RIGHT;
    if (c == ' ' || c == '\n' || c == '\r') return BTN_SELECT;
  }

  // 2. Checa botoes analogicos no pino A0 com debounce de 25 ms
  Button raw = readRawShieldButton();
  unsigned long now = millis();
  if (raw != lastRawBtn) {
    lastDebounceMs = now;
    lastRawBtn = raw;
  }

  if ((now - lastDebounceMs) >= 25 && raw != stableBtn) {
    stableBtn = raw;
    if (stableBtn != BTN_NONE) {
      return stableBtn;
    }
  }
  return BTN_NONE;
}

// --- EEPROM High Score ---
void initHighScores() {
  if (EEPROM.read(EEPROM_MAGIC_ADDR) != EEPROM_MAGIC) {
    EEPROM.write(EEPROM_MAGIC_ADDR, EEPROM_MAGIC);
    EEPROM.write(EEPROM_HIGH_WRAP, 0);
    EEPROM.write(EEPROM_HIGH_WALL, 0);
  }
}

uint8_t getHighScore() {
  return EEPROM.read(wallMode ? EEPROM_HIGH_WALL : EEPROM_HIGH_WRAP);
}

bool updateHighScore(uint8_t newScore) {
  int addr = wallMode ? EEPROM_HIGH_WALL : EEPROM_HIGH_WRAP;
  uint8_t best = EEPROM.read(addr);
  if (newScore > best) {
    EEPROM.write(addr, newScore);
    return true;
  }
  return false;
}

// --- Logica do Tabuleiro ---
bool isOpposite(Dir a, Dir b) {
  return (a == DIR_RIGHT && b == DIR_LEFT) ||
         (a == DIR_LEFT  && b == DIR_RIGHT) ||
         (a == DIR_UP    && b == DIR_DOWN) ||
         (a == DIR_DOWN  && b == DIR_UP);
}

void queueDirection(Dir d) {
  Dir ref = hasQueued1 ? queuedDir1 : currentDir;
  if (d == ref || isOpposite(d, ref)) {
    return;
  }
  if (!hasQueued1) {
    queuedDir1 = d;
    hasQueued1 = true;
  } else if (!hasQueued2 && d != queuedDir1 && !isOpposite(d, queuedDir1)) {
    queuedDir2 = d;
    hasQueued2 = true;
  }
}

bool isSnakeAt(uint8_t x, uint8_t y, bool ignoreTail = false) {
  uint8_t limit = ignoreTail ? (snakeLen - 1) : snakeLen;
  for (uint8_t i = 0; i < limit; i++) {
    if (snakeX[i] == x && snakeY[i] == y) {
      return true;
    }
  }
  return false;
}

void spawnFood() {
  uint8_t freeCount = 0;
  for (uint8_t y = 0; y < GRID_H; y++) {
    for (uint8_t x = 0; x < GRID_W; x++) {
      if (!isSnakeAt(x, y)) {
        freeCount++;
      }
    }
  }
  if (freeCount == 0) return;

  uint8_t target = random(freeCount);
  uint8_t idx = 0;
  for (uint8_t y = 0; y < GRID_H; y++) {
    for (uint8_t x = 0; x < GRID_W; x++) {
      if (!isSnakeAt(x, y)) {
        if (idx == target) {
          foodX = x;
          foodY = y;
          return;
        }
        idx++;
      }
    }
  }
}

CellType getCell(uint8_t x, uint8_t y) {
  if (isSnakeAt(x, y)) return CELL_SNAKE;
  if (x == foodX && y == foodY) return CELL_FOOD;
  return CELL_EMPTY;
}

char mapPairToChar(CellType top, CellType bot) {
  if (top == CELL_EMPTY && bot == CELL_EMPTY) return ' ';
  if (top == CELL_SNAKE && bot == CELL_EMPTY) return (char)0;
  if (top == CELL_EMPTY && bot == CELL_SNAKE) return (char)1;
  if (top == CELL_SNAKE && bot == CELL_SNAKE) return (char)2;
  if (top == CELL_FOOD  && bot == CELL_EMPTY) return (char)3;
  if (top == CELL_EMPTY && bot == CELL_FOOD)  return (char)4;
  if (top == CELL_SNAKE && bot == CELL_FOOD)  return (char)5;
  if (top == CELL_FOOD  && bot == CELL_SNAKE) return (char)6;
  return ' ';
}

void renderBoard() {
  for (uint8_t lcdRow = 0; lcdRow < 2; lcdRow++) {
    lcd.setCursor(0, lcdRow);
    uint8_t topY = lcdRow * 2;
    uint8_t botY = topY + 1;
    for (uint8_t x = 0; x < GRID_W; x++) {
      CellType top = getCell(x, topY);
      CellType bot = getCell(x, botY);
      lcd.write(mapPairToChar(top, bot));
    }
  }
}

// --- Telas de Menu, Pausa e Fim de Jogo ---
void showMenu() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("SNAKE 16x4 "));
  lcd.write((uint8_t)7);
  lcd.print(':');
  uint8_t best = getHighScore();
  if (best < 10) lcd.print('0');
  lcd.print(best);

  lcd.setCursor(0, 1);
  if (wallMode) {
    lcd.print(F("<PAREDE> [START]"));
  } else {
    lcd.print(F("<LIVRE>  [START]"));
  }
}

void startGame() {
  randomSeed(micros() ^ analogRead(A1) ^ analogRead(A2));

  snakeLen = 3;
  snakeX[0] = 4; snakeY[0] = 1; // Cabeca
  snakeX[1] = 3; snakeY[1] = 1;
  snakeX[2] = 2; snakeY[2] = 1;

  currentDir = DIR_RIGHT;
  hasQueued1 = false;
  hasQueued2 = false;
  score = 0;
  stepDelayMs = 240;
  isPaused = false;
  inGame = true;

  spawnFood();
  lcd.clear();
  renderBoard();
  lastStepMs = millis();

  Serial.println(F("=== NOVO JOGO INICIADO ==="));
}

void showPauseScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("== PAUSADO ==   "));
  lcd.setCursor(0, 1);
  lcd.print(F("Pts:"));
  lcd.print(score);
  lcd.print(F("  [SELECT]"));
}

void finishGame(bool victory) {
  inGame = false;
  bool newRecord = updateHighScore(score);

  Serial.print(victory ? F("VITORIA! ") : F("FIM DE JOGO! "));
  Serial.print(F("Pontos: "));
  Serial.print(score);
  if (newRecord) Serial.print(F(" (NOVO RECORDE!)"));
  Serial.println();

  // Pisca brevemente o tabuleiro antes de mostrar o placar
  for (uint8_t i = 0; i < 2; i++) {
    lcd.noDisplay();
    delay(180);
    lcd.display();
    delay(180);
  }
  delay(250);

  lcd.clear();
  lcd.setCursor(0, 0);
  if (victory) {
    lcd.print(F("TELA ZERADA! "));
    lcd.write((uint8_t)7);
  } else if (newRecord) {
    lcd.print(F("NOVO RECORDE! "));
    lcd.write((uint8_t)7);
  } else {
    lcd.print(F("FIM DE JOGO!"));
  }

  lcd.setCursor(0, 1);
  lcd.print(F("Pts:"));
  lcd.print(score);
  lcd.print(F(" Rec:"));
  lcd.print(getHighScore());

  // Aguarda soltar e apertar SELECT (ou 4s + qualquer botao)
  unsigned long endWait = millis();
  while (true) {
    Button b = pollButtonPress();
    if (b == BTN_SELECT || (b != BTN_NONE && (millis() - endWait) > 800)) {
      break;
    }
    delay(10);
  }

  showMenu();
}

void stepGame() {
  if (hasQueued1) {
    currentDir = queuedDir1;
    if (hasQueued2) {
      queuedDir1 = queuedDir2;
      hasQueued2 = false;
    } else {
      hasQueued1 = false;
    }
  }

  int8_t nextX = (int8_t)snakeX[0];
  int8_t nextY = (int8_t)snakeY[0];

  switch (currentDir) {
    case DIR_RIGHT: nextX++; break;
    case DIR_LEFT:  nextX--; break;
    case DIR_UP:    nextY--; break;
    case DIR_DOWN:  nextY++; break;
  }

  // Verifica bordas
  if (wallMode) {
    if (nextX < 0 || nextX >= (int8_t)GRID_W || nextY < 0 || nextY >= (int8_t)GRID_H) {
      finishGame(false);
      return;
    }
  } else {
    if (nextX < 0) nextX = GRID_W - 1;
    else if (nextX >= (int8_t)GRID_W) nextX = 0;
    if (nextY < 0) nextY = GRID_H - 1;
    else if (nextY >= (int8_t)GRID_H) nextY = 0;
  }

  bool eating = ((uint8_t)nextX == foodX && (uint8_t)nextY == foodY);

  // Colisao com o proprio corpo (se nao estiver comendo, a cauda vai sair do lugar)
  if (isSnakeAt((uint8_t)nextX, (uint8_t)nextY, !eating)) {
    finishGame(false);
    return;
  }

  // Desloca segmentos do corpo
  if (eating && snakeLen < MAX_SNAKE) {
    snakeLen++;
  }
  for (uint8_t i = snakeLen - 1; i > 0; i--) {
    snakeX[i] = snakeX[i - 1];
    snakeY[i] = snakeY[i - 1];
  }
  snakeX[0] = (uint8_t)nextX;
  snakeY[0] = (uint8_t)nextY;

  if (eating) {
    score++;
    // Acelera gradualmente ate 95 ms por passo
    if (stepDelayMs > 95) {
      stepDelayMs -= 5;
    }
    Serial.print(F("Pontos: "));
    Serial.println(score);

    if (snakeLen >= MAX_SNAKE) {
      renderBoard();
      finishGame(true);
      return;
    }
    spawnFood();
  }

  renderBoard();
}

void setup() {
  Serial.begin(115200);

  lcd.begin(16, 2);
  lcd.createChar(0, glyphSnakeTop);
  lcd.createChar(1, glyphSnakeBot);
  lcd.createChar(2, glyphSnakeBoth);
  lcd.createChar(3, glyphFoodTop);
  lcd.createChar(4, glyphFoodBot);
  lcd.createChar(5, glyphSnakeTopFoodBot);
  lcd.createChar(6, glyphFoodTopSnakeBot);
  lcd.createChar(7, glyphTrophy);

  initHighScores();

  Serial.println(F("SNAKE 16x4 pronto! Use os botoes do LCD Shield ou W/A/S/D."));
  showMenu();
}

void loop() {
  Button btn = pollButtonPress();

  if (!inGame) {
    if (btn == BTN_LEFT || btn == BTN_RIGHT) {
      wallMode = !wallMode;
      showMenu();
    } else if (btn == BTN_SELECT || btn == BTN_UP || btn == BTN_DOWN) {
      startGame();
    }
    return;
  }

  // Durante o jogo
  if (btn == BTN_SELECT) {
    isPaused = !isPaused;
    if (isPaused) {
      showPauseScreen();
    } else {
      lcd.clear();
      renderBoard();
      lastStepMs = millis();
    }
    return;
  }

  if (isPaused) {
    return;
  }

  if (btn == BTN_UP)    queueDirection(DIR_UP);
  if (btn == BTN_DOWN)  queueDirection(DIR_DOWN);
  if (btn == BTN_LEFT)  queueDirection(DIR_LEFT);
  if (btn == BTN_RIGHT) queueDirection(DIR_RIGHT);

  unsigned long now = millis();
  if ((now - lastStepMs) >= stepDelayMs) {
    lastStepMs = now;
    stepGame();
  }
}
