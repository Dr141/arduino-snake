/*
 * SNAKEDUINO 16x4 v2.0 - Arduino Uno + LCD Keypad Shield (16x2)
 *
 * Novidades da v2.0:
 *   1. Efeitos Sonoros 8-bit (nao-bloqueantes) para Buzzer no pino A1 + GND
 *      (com opcao de Mute apertando DOWN no menu ou 'M' no PC).
 *   2. 3 Modos de Jogo + Campanha com 5 Fases e Obstaculos:
 *        - <LIVRE>  : Sem paredes nas bordas, velocidade progressiva.
 *        - <PAREDE> : Bordas fatais, velocidade progressiva.
 *        - <FASES>  : Niveis 1 a 5 com pilares/labirintos (usando bloco ROM 0xFF
 *                     do HD44780 sem gastar slots extras da CGRAM!).
 *   3. Recordes independentes salvos na EEPROM para cada um dos 3 modos.
 *   4. Telemetria em tempo real via USB Serial (115200 baud) para o Painel Arcade
 *      ao vivo no PC (dashboard.py), com controle simultaneo pelo Shield e PC!
 */

#include <LiquidCrystal.h>
#include <EEPROM.h>

// Pinagem padrao do LCD Keypad Shield 1602 (RS, EN, D4, D5, D6, D7)
// Pino 10 fica como INPUT (padrao) para manter o backlight aceso com seguranca.
LiquidCrystal lcd(8, 9, 4, 5, 6, 7);

const uint8_t PIN_BUTTONS = A0;
const uint8_t PIN_BUZZER  = A1; // Pino livre exposto na barra lateral direita do Shield

// Dimensoes do tabuleiro virtual (16 colunas x 4 sub-linhas)
const uint8_t GRID_W = 16;
const uint8_t GRID_H = 4;
const uint8_t MAX_SNAKE = GRID_W * GRID_H; // 64 segmentos

// Estados de cada sub-celula
enum CellType : uint8_t {
  CELL_EMPTY = 0,
  CELL_SNAKE = 1,
  CELL_FOOD  = 2,
  CELL_WALL  = 3
};

// Modos de jogo
enum GameMode : uint8_t {
  MODE_FREE   = 0, // Atravessa bordas
  MODE_WALL   = 1, // Bate nas bordas
  MODE_STAGES = 2, // 5 fases progressivas com obstaculos
  MODE_COUNT  = 3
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

// Enderecos da EEPROM (migra automaticamente da v1 0x5A para v2 0x5B)
const int EEPROM_MAGIC_ADDR  = 0;
const int EEPROM_HIGH_FREE   = 1;
const int EEPROM_HIGH_WALL   = 2;
const int EEPROM_HIGH_STAGES = 3;
const uint8_t EEPROM_MAGIC_V1 = 0x5A;
const uint8_t EEPROM_MAGIC_V2 = 0x5B;

// Caracteres customizados CGRAM (0..6 para combinacoes topo/base, 7 para trofeu)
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

// --- Motor de Efeitos Sonoros 8-bit Nao-Bloqueante ---
struct ToneStep {
  uint16_t freq;
  uint16_t durMs;
};

const uint8_t MAX_SFX_NOTES = 6;
ToneStep sfxQueue[MAX_SFX_NOTES];
uint8_t sfxCount = 0;
uint8_t sfxIndex = 0;
unsigned long sfxStepStartMs = 0;
bool sfxPlaying = false;
bool soundEnabled = true;

// Estado do jogo
GameMode gameMode = MODE_FREE;
uint8_t currentStage = 1; // 1..5 no MODE_STAGES
const uint8_t FRUITS_PER_STAGE = 5;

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

bool inGame = false;
bool isPaused = false;

uint8_t score = 0;
unsigned long lastStepMs = 0;
uint16_t stepDelayMs = 235;

Button lastRawBtn = BTN_NONE;
Button stableBtn = BTN_NONE;
unsigned long lastDebounceMs = 0;

// Prototipos
void showMenu();
void sendTelemetry();
void sendEvent(const __FlashStringHelper* msg);

// --- Implementacao do Audio ---
void playSfx(const ToneStep* notes, uint8_t count, const __FlashStringHelper* tag) {
  Serial.print(F("@SFX "));
  Serial.println(tag);

  if (!soundEnabled || count == 0) {
    return;
  }
  if (count > MAX_SFX_NOTES) count = MAX_SFX_NOTES;
  for (uint8_t i = 0; i < count; i++) {
    sfxQueue[i] = notes[i];
  }
  sfxCount = count;
  sfxIndex = 0;
  sfxPlaying = true;
  sfxStepStartMs = millis();
  if (sfxQueue[0].freq > 0) {
    tone(PIN_BUZZER, sfxQueue[0].freq);
  } else {
    noTone(PIN_BUZZER);
  }
}

void updateAudio() {
  if (!sfxPlaying) return;
  unsigned long now = millis();
  if ((now - sfxStepStartMs) >= sfxQueue[sfxIndex].durMs) {
    sfxIndex++;
    if (sfxIndex >= sfxCount) {
      noTone(PIN_BUZZER);
      sfxPlaying = false;
    } else {
      sfxStepStartMs = now;
      if (sfxQueue[sfxIndex].freq > 0) {
        tone(PIN_BUZZER, sfxQueue[sfxIndex].freq);
      } else {
        noTone(PIN_BUZZER);
      }
    }
  }
}

void sfxMenuBlip() {
  const ToneStep n[] = {{880, 28}};
  playSfx(n, 1, F("BLIP"));
}

void sfxStart() {
  const ToneStep n[] = {{523, 55}, {659, 55}, {784, 80}};
  playSfx(n, 3, F("START"));
}

void sfxEat() {
  const ToneStep n[] = {{988, 35}, {1319, 65}};
  playSfx(n, 2, F("EAT"));
}

void sfxPause() {
  const ToneStep n[] = {{659, 50}, {523, 70}};
  playSfx(n, 2, F("PAUSE"));
}

void sfxLevelUp() {
  const ToneStep n[] = {{523, 60}, {659, 60}, {784, 60}, {1047, 130}};
  playSfx(n, 4, F("LEVELUP"));
}

void sfxGameOver() {
  const ToneStep n[] = {{392, 90}, {349, 90}, {330, 90}, {262, 200}};
  playSfx(n, 4, F("GAMEOVER"));
}

void sfxNewRecord() {
  const ToneStep n[] = {{523, 65}, {659, 65}, {784, 65}, {1047, 90}, {784, 55}, {1047, 160}};
  playSfx(n, 6, F("RECORD"));
}

// --- EEPROM High Scores ---
void initHighScores() {
  uint8_t magic = EEPROM.read(EEPROM_MAGIC_ADDR);
  if (magic == EEPROM_MAGIC_V1) {
    // Migra recordes anteriores preservando LIVRE e PAREDE
    EEPROM.write(EEPROM_HIGH_STAGES, 0);
    EEPROM.write(EEPROM_MAGIC_ADDR, EEPROM_MAGIC_V2);
  } else if (magic != EEPROM_MAGIC_V2) {
    EEPROM.write(EEPROM_MAGIC_ADDR, EEPROM_MAGIC_V2);
    EEPROM.write(EEPROM_HIGH_FREE, 0);
    EEPROM.write(EEPROM_HIGH_WALL, 0);
    EEPROM.write(EEPROM_HIGH_STAGES, 0);
  }
}

int getModeEepromAddr(GameMode m) {
  if (m == MODE_WALL)   return EEPROM_HIGH_WALL;
  if (m == MODE_STAGES) return EEPROM_HIGH_STAGES;
  return EEPROM_HIGH_FREE;
}

uint8_t getHighScore() {
  return EEPROM.read(getModeEepromAddr(gameMode));
}

bool updateHighScore(uint8_t newScore) {
  int addr = getModeEepromAddr(gameMode);
  uint8_t best = EEPROM.read(addr);
  if (newScore > best) {
    EEPROM.write(addr, newScore);
    return true;
  }
  return false;
}

// --- Obstaculos e Bordas por Modo / Fase ---
bool hasSolidBorders() {
  if (gameMode == MODE_WALL) return true;
  if (gameMode == MODE_STAGES && currentStage >= 4) return true;
  return false;
}

// Cada obstaculo ocupa 1 caractere inteiro do LCD (2 sub-celulas verticais:
// lcdRow 0 -> y=0,1; lcdRow 1 -> y=2,3) e eh desenhado com (char)0xFF da ROM.
bool isWallBlock(uint8_t x, uint8_t lcdRow) {
  if (gameMode != MODE_STAGES) return false;

  switch (currentStage) {
    case 1:
      return false;
    case 2:
      // 2 pilares alternados (zigue-zague aberto)
      return (x == 5 && lcdRow == 0) ||
             (x == 10 && lcdRow == 1);
    case 3:
      // 3 pilares cruzados
      return (x == 3 && lcdRow == 1) ||
             (x == 8 && lcdRow == 0) ||
             (x == 12 && lcdRow == 1);
    case 4:
      // Bordas ativas + 2 pilares
      return (x == 5 && lcdRow == 0) ||
             (x == 10 && lcdRow == 1);
    default: // Fase 5 (Chefao)
      // Bordas ativas + slalom de 3 pilares
      return (x == 4 && lcdRow == 0) ||
             (x == 8 && lcdRow == 1) ||
             (x == 12 && lcdRow == 0);
  }
}

bool isWallAt(uint8_t x, uint8_t y) {
  return isWallBlock(x, y / 2);
}

// --- Leitura de Botoes e Comandos Serial ---
Button readRawShieldButton() {
  int adc = analogRead(PIN_BUTTONS);
  if (adc < 60)  return BTN_RIGHT;
  if (adc < 200) return BTN_UP;
  if (adc < 400) return BTN_DOWN;
  if (adc < 600) return BTN_LEFT;
  if (adc < 850) return BTN_SELECT;
  return BTN_NONE;
}

void toggleSound() {
  soundEnabled = !soundEnabled;
  if (!soundEnabled) {
    noTone(PIN_BUZZER);
    sfxPlaying = false;
  } else {
    sfxMenuBlip();
  }
  sendEvent(soundEnabled ? F("Som ativado") : F("Som mutado"));
  if (!inGame) {
    showMenu();
  }
  sendTelemetry();
}

Button pollButtonPress() {
  // 1. Comandos via USB Serial (Painel PC ou Monitor Serial)
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == 'w' || c == 'W') return BTN_UP;
    if (c == 's' || c == 'S') return BTN_DOWN;
    if (c == 'a' || c == 'A') return BTN_LEFT;
    if (c == 'd' || c == 'D') return BTN_RIGHT;
    if (c == ' ' || c == '\n' || c == '\r') return BTN_SELECT;
    if (c == 'm' || c == 'M') {
      toggleSound();
      continue;
    }
    if (c == 'q' || c == 'Q') {
      sendTelemetry();
      continue;
    }
    if (!inGame && (c >= '1' && c <= '3')) {
      gameMode = (GameMode)(c - '1');
      sfxMenuBlip();
      showMenu();
      sendTelemetry();
    }
  }

  // 2. Botoes analogicos no pino A0 com debounce de 25 ms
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

// --- Logica do Jogo ---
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

bool isCellOccupied(uint8_t x, uint8_t y) {
  return isWallAt(x, y) || isSnakeAt(x, y);
}

void spawnFood() {
  uint8_t freeCount = 0;
  for (uint8_t y = 0; y < GRID_H; y++) {
    for (uint8_t x = 0; x < GRID_W; x++) {
      if (!isCellOccupied(x, y)) {
        freeCount++;
      }
    }
  }
  if (freeCount == 0) return;

  uint8_t target = random(freeCount);
  uint8_t idx = 0;
  for (uint8_t y = 0; y < GRID_H; y++) {
    for (uint8_t x = 0; x < GRID_W; x++) {
      if (!isCellOccupied(x, y)) {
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
  if (isWallAt(x, y))  return CELL_WALL;
  if (isSnakeAt(x, y)) return CELL_SNAKE;
  if (x == foodX && y == foodY) return CELL_FOOD;
  return CELL_EMPTY;
}

char mapPairToChar(CellType top, CellType bot) {
  if (top == CELL_WALL || bot == CELL_WALL)   return (char)0xFF;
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

// --- Telemetria para o Painel Ao Vivo no PC ---
const __FlashStringHelper* getModeName() {
  if (gameMode == MODE_WALL)   return F("PAREDE");
  if (gameMode == MODE_STAGES) return F("FASES");
  return F("LIVRE");
}

void sendEvent(const __FlashStringHelper* msg) {
  Serial.print(F("@EVENT "));
  Serial.println(msg);
}

void sendTelemetry() {
  Serial.print(F("@STATE mode="));
  Serial.print(getModeName());
  Serial.print(F(" stage="));
  Serial.print(gameMode == MODE_STAGES ? currentStage : 1);
  Serial.print(F(" score="));
  Serial.print(score);
  Serial.print(F(" best="));
  Serial.print(getHighScore());
  Serial.print(F(" len="));
  Serial.print(snakeLen);
  Serial.print(F(" delay="));
  Serial.print(stepDelayMs);
  Serial.print(F(" inGame="));
  Serial.print(inGame ? 1 : 0);
  Serial.print(F(" paused="));
  Serial.print(isPaused ? 1 : 0);
  Serial.print(F(" sound="));
  Serial.print(soundEnabled ? 1 : 0);
  Serial.print(F(" borders="));
  Serial.println(hasSolidBorders() ? 1 : 0);

  Serial.print(F("@BOARD "));
  for (uint8_t y = 0; y < GRID_H; y++) {
    for (uint8_t x = 0; x < GRID_W; x++) {
      if (!inGame) {
        Serial.write('.');
      } else if (isWallAt(x, y)) {
        Serial.write('#');
      } else if (snakeX[0] == x && snakeY[0] == y) {
        Serial.write('O');
      } else if (isSnakeAt(x, y)) {
        Serial.write('o');
      } else if (x == foodX && y == foodY) {
        Serial.write('*');
      } else {
        Serial.write('.');
      }
    }
  }
  Serial.println();
}

// --- Telas de Menu, Transicao de Fase, Pausa e Fim de Jogo ---
void showMenu() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("SNAKE"));
  lcd.print(soundEnabled ? F(" ") : F("x"));
  lcd.print(F("     "));
  lcd.write((uint8_t)7);
  lcd.print(':');
  uint8_t best = getHighScore();
  if (best < 10) lcd.print('0');
  lcd.print(best);

  lcd.setCursor(0, 1);
  if (gameMode == MODE_FREE) {
    lcd.print(F("<LIVRE>  [START]"));
  } else if (gameMode == MODE_WALL) {
    lcd.print(F("<PAREDE> [START]"));
  } else {
    lcd.print(F("<FASES>  [START]"));
  }
}

void resetSnakeForStage(uint8_t startLen) {
  if (startLen < 3) startLen = 3;
  if (startLen > 6) startLen = 6;
  snakeLen = startLen;

  // Posiciona com seguranca na linha livre y=2 (ou y=1 na Fase 1/2)
  uint8_t safeY = 2;
  // Em todas as fases (1..5), x=0..2 na linha y=2 (lcdRow=1) eh 100% livre de pilares!
  // (Na Fase 3 ha pilar em x=3,lcdRow=1 -> entao usamos y=0 para Fase 3!)
  if (gameMode == MODE_STAGES && currentStage == 3) {
    safeY = 0;
  }

  for (uint8_t i = 0; i < snakeLen; i++) {
    snakeX[i] = (i <= 2) ? (2 - i) : 0;
    snakeY[i] = safeY;
  }

  currentDir = DIR_RIGHT;
  hasQueued1 = false;
  hasQueued2 = false;
}

void showStageBanner(uint8_t stageNum) {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("  == FASE "));
  lcd.print(stageNum);
  lcd.print(F(" ==  "));

  lcd.setCursor(0, 1);
  if (stageNum == 1)      lcd.print(F(" Aquecimento!   "));
  else if (stageNum == 2) lcd.print(F(" Pilares Duplos "));
  else if (stageNum == 3) lcd.print(F(" Portao Cruzado "));
  else if (stageNum == 4) lcd.print(F(" BORDAS ATIVAS! "));
  else                    lcd.print(F(" LABIRINTO FINAL"));

  // Mantem o audio tocando durante o banner
  unsigned long t0 = millis();
  while ((millis() - t0) < 1150) {
    updateAudio();
    delay(5);
  }
}

void startGame() {
  randomSeed(micros() ^ analogRead(A4) ^ analogRead(A5));

  currentStage = 1;
  score = 0;
  stepDelayMs = 235;
  isPaused = false;
  inGame = true;

  resetSnakeForStage(3);
  sfxStart();

  if (gameMode == MODE_STAGES) {
    showStageBanner(1);
  }

  spawnFood();
  lcd.clear();
  renderBoard();
  lastStepMs = millis();

  sendEvent(F("Nova partida iniciada!"));
  sendTelemetry();
}

void advanceStage() {
  currentStage++;
  sfxLevelUp();

  Serial.print(F("@EVENT Subiu para a FASE "));
  Serial.println(currentStage);

  showStageBanner(currentStage);

  // Reposiciona a cobra com seguranca no novo mapa com bonus leve de tamanho
  resetSnakeForStage(2 + currentStage);
  if (stepDelayMs > 115) {
    stepDelayMs -= 10;
  }

  spawnFood();
  lcd.clear();
  renderBoard();
  lastStepMs = millis();
  sendTelemetry();
}

void showPauseScreen() {
  lcd.clear();
  lcd.setCursor(0, 0);
  if (gameMode == MODE_STAGES) {
    lcd.print(F("PAUSA  [FASE "));
    lcd.print(currentStage);
    lcd.print(F("] "));
  } else {
    lcd.print(F("== PAUSADO ==   "));
  }
  lcd.setCursor(0, 1);
  lcd.print(F("Pts:"));
  lcd.print(score);
  lcd.print(F("  [SELECT]"));
}

void finishGame(bool victory) {
  inGame = false;
  isPaused = false;
  bool newRecord = updateHighScore(score);

  if (victory || newRecord) {
    sfxNewRecord();
  } else {
    sfxGameOver();
  }

  sendEvent(victory ? F("VITORIA! Tela zerada!") :
            (newRecord ? F("FIM DE JOGO - NOVO RECORDE!") : F("FIM DE JOGO")));
  sendTelemetry();

  // Pisca o tabuleiro mantendo o som 8-bit rodando
  for (uint8_t i = 0; i < 2; i++) {
    lcd.noDisplay();
    unsigned long t = millis();
    while (millis() - t < 180) { updateAudio(); delay(5); }
    lcd.display();
    t = millis();
    while (millis() - t < 180) { updateAudio(); delay(5); }
  }

  lcd.clear();
  lcd.setCursor(0, 0);
  if (victory) {
    lcd.print(F("ZEROU TUDO!  "));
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

  unsigned long endWait = millis();
  while (true) {
    updateAudio();
    Button b = pollButtonPress();
    if (b == BTN_SELECT || (b != BTN_NONE && (millis() - endWait) > 800)) {
      break;
    }
    delay(10);
  }

  showMenu();
  sendTelemetry();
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
  if (hasSolidBorders()) {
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

  uint8_t ux = (uint8_t)nextX;
  uint8_t uy = (uint8_t)nextY;

  // Verifica colisao com obstaculos das fases
  if (isWallAt(ux, uy)) {
    finishGame(false);
    return;
  }

  bool eating = (ux == foodX && uy == foodY);

  // Verifica colisao com o proprio corpo
  if (isSnakeAt(ux, uy, !eating)) {
    finishGame(false);
    return;
  }

  // Move corpo
  if (eating && snakeLen < MAX_SNAKE) {
    snakeLen++;
  }
  for (uint8_t i = snakeLen - 1; i > 0; i--) {
    snakeX[i] = snakeX[i - 1];
    snakeY[i] = snakeY[i - 1];
  }
  snakeX[0] = ux;
  snakeY[0] = uy;

  if (eating) {
    score++;
    if (stepDelayMs > 95) {
      stepDelayMs -= 4;
    }

    // Checa progressao de fase no modo Campanha (<FASES>)
    if (gameMode == MODE_STAGES && currentStage < 5 && (score % FRUITS_PER_STAGE == 0)) {
      renderBoard();
      advanceStage();
      return;
    }

    sfxEat();

    // Checa se preencheu todo o espaco livre do mapa
    uint8_t totalWalls = 0;
    for (uint8_t wy = 0; wy < GRID_H; wy++) {
      for (uint8_t wx = 0; wx < GRID_W; wx++) {
        if (isWallAt(wx, wy)) totalWalls++;
      }
    }
    if (snakeLen >= (MAX_SNAKE - totalWalls)) {
      renderBoard();
      finishGame(true);
      return;
    }
    spawnFood();
  }

  renderBoard();
  sendTelemetry();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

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

  sendEvent(F("SNAKE 16x4 v2.0 pronto!"));
  showMenu();
  sendTelemetry();
}

void loop() {
  updateAudio();
  Button btn = pollButtonPress();

  if (!inGame) {
    if (btn == BTN_LEFT) {
      gameMode = (GameMode)((gameMode + MODE_COUNT - 1) % MODE_COUNT);
      sfxMenuBlip();
      showMenu();
      sendTelemetry();
    } else if (btn == BTN_RIGHT) {
      gameMode = (GameMode)((gameMode + 1) % MODE_COUNT);
      sfxMenuBlip();
      showMenu();
      sendTelemetry();
    } else if (btn == BTN_DOWN) {
      // Atalho no proprio Shield para ligar/mutar som no menu!
      toggleSound();
    } else if (btn == BTN_SELECT || btn == BTN_UP) {
      startGame();
    }
    return;
  }

  // Durante a partida
  if (btn == BTN_SELECT) {
    isPaused = !isPaused;
    sfxPause();
    if (isPaused) {
      showPauseScreen();
      sendEvent(F("Jogo pausado"));
    } else {
      lcd.clear();
      renderBoard();
      lastStepMs = millis();
      sendEvent(F("Jogo retomado"));
    }
    sendTelemetry();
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
