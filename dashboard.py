#!/usr/bin/env python3
"""
SNAKEDUINO 16x4 - Painel Arcade Ao Vivo no PC (Zero dependencias externas!)

Recursos:
  - Conecta automaticamente ao Arduino Uno (/dev/ttyACM* ou /dev/ttyUSB*) a 115200 baud.
  - Espelha o tabuleiro 16x4 em tempo real no terminal com cores estilo Arcade.
  - Exibe Pontos, Recorde, Modo (LIVRE / PAREDE / FASES), Fase (1..5), Velocidade e Log.
  - Sintetizador 8-bit integrado no PC (via aplay / pw-play): toca os efeitos sonoros
    nas caixas de som do computador sincronizados com o Arduino!
  - Controle duplo: jogue pelos botoes do LCD Shield OU pelas Setas / W-A-S-D do PC!
"""

import argparse
import collections
import curses
import glob
import io
import os
import select
import shutil
import subprocess
import sys
import termios
import threading
import time
import wave


# Melodias 8-bit (frequencia Hz, duracao ms) espelhando o Arduino
SFX_MELODIES = {
    "BLIP":     [(880, 28)],
    "START":    [(523, 55), (659, 55), (784, 80)],
    "EAT":      [(988, 35), (1319, 65)],
    "PAUSE":    [(659, 50), (523, 70)],
    "LEVELUP":  [(523, 60), (659, 60), (784, 60), (1047, 130)],
    "GAMEOVER": [(392, 90), (349, 90), (330, 90), (262, 200)],
    "RECORD":   [(523, 65), (659, 65), (784, 65), (1047, 90), (784, 55), (1047, 160)],
}


class ChiptunePlayer:
    """Gera ondas quadradas 8-bit em memoria e reproduz via aplay/pw-play sem travar."""

    def __init__(self) -> None:
        self.enabled = True
        self.aplay_bin = shutil.which("aplay")
        self.pwplay_bin = shutil.which("pw-play")
        self._wav_cache: dict[str, bytes] = {}
        self._prebuild_wavs()

    def _prebuild_wavs(self, sample_rate: int = 22050) -> None:
        for name, notes in SFX_MELODIES.items():
            pcm = bytearray()
            for freq, dur_ms in notes:
                n_samples = int(sample_rate * (dur_ms / 1000.0))
                if freq <= 0:
                    pcm.extend(b"\x80" * n_samples)
                else:
                    period = max(2, int(sample_rate / freq))
                    half = period // 2
                    for i in range(n_samples):
                        # Onda quadrada 8-bit suave (amplitude moderada)
                        pcm.append(164 if (i % period) < half else 92)
                # Pequena pausa de 8 ms entre notas para definicao chiptune
                pcm.extend(b"\x80" * int(sample_rate * 0.008))

            buf = io.BytesIO()
            with wave.open(buf, "wb") as wf:
                wf.setnchannels(1)
                wf.setsampwidth(1)
                wf.setframerate(sample_rate)
                wf.writeframes(bytes(pcm))
            self._wav_cache[name] = buf.getvalue()

    def play(self, tag: str) -> None:
        if not self.enabled or tag not in self._wav_cache:
            return
        data = self._wav_cache[tag]
        if self.aplay_bin:
            cmd = [self.aplay_bin, "-q", "-"]
        elif self.pwplay_bin:
            cmd = [self.pwplay_bin, "-"]
        else:
            return

        def _worker() -> None:
            try:
                proc = subprocess.Popen(
                    cmd,
                    stdin=subprocess.PIPE,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
                proc.communicate(input=data, timeout=2.0)
            except Exception:
                pass

        threading.Thread(target=_worker, daemon=True).start()


def autodetect_port() -> str | None:
    candidates = sorted(glob.glob("/dev/ttyACM*") + glob.glob("/dev/ttyUSB*"))
    return candidates[0] if candidates else None


def open_serial(port: str) -> int:
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    # Modo raw 115200 8N1
    attrs[0] = 0  # iflag
    attrs[1] = 0  # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
    attrs[3] = 0  # lflag
    attrs[4] = termios.B115200  # ispeed
    attrs[5] = termios.B115200  # ospeed
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd


class GameState:
    def __init__(self) -> None:
        self.mode = "LIVRE"
        self.stage = 1
        self.score = 0
        self.best = 0
        self.length = 3
        self.delay = 235
        self.in_game = False
        self.paused = False
        self.arduino_sound = True
        self.borders = False
        self.board = "." * 64
        self.events: collections.deque[str] = collections.deque(maxlen=6)
        self.connected = False
        self.last_rx = 0.0

    def parse_line(self, line: str, player: ChiptunePlayer) -> None:
        line = line.strip()
        if not line:
            return
        self.connected = True
        self.last_rx = time.time()

        if line.startswith("@STATE "):
            parts = line[7:].split()
            kv = {}
            for p in parts:
                if "=" in p:
                    k, v = p.split("=", 1)
                    kv[k] = v
            self.mode = kv.get("mode", self.mode)
            self.stage = int(kv.get("stage", self.stage))
            self.score = int(kv.get("score", self.score))
            self.best = int(kv.get("best", self.best))
            self.length = int(kv.get("len", self.length))
            self.delay = int(kv.get("delay", self.delay))
            self.in_game = kv.get("inGame", "0") == "1"
            self.paused = kv.get("paused", "0") == "1"
            self.arduino_sound = kv.get("sound", "1") == "1"
            self.borders = kv.get("borders", "0") == "1"

        elif line.startswith("@BOARD "):
            raw = line[7:].strip()
            if len(raw) == 64:
                self.board = raw

        elif line.startswith("@SFX "):
            tag = line[5:].strip()
            if self.arduino_sound:
                player.play(tag)

        elif line.startswith("@EVENT "):
            msg = line[7:].strip()
            stamp = time.strftime("%H:%M:%S")
            self.events.appendleft(f"[{stamp}] {msg}")


def speed_bar(delay_ms: int, width: int = 12) -> str:
    # 235ms (lento) -> 95ms (maximo)
    ratio = max(0.0, min(1.0, (240 - delay_ms) / 145.0))
    filled = max(1, int(round(ratio * width)))
    return "█" * filled + "░" * (width - filled)


def safe_addstr(stdscr: curses.window, y: int, x: int, text: str, attr: int = 0) -> None:
    max_y, max_x = stdscr.getmaxyx()
    if y < 0 or y >= max_y or x >= max_x:
        return
    avail = max_x - x - 1
    if avail <= 0:
        return
    try:
        stdscr.addstr(y, x, text[:avail], attr)
    except curses.error:
        pass


def run_tui(stdscr: curses.window, port: str) -> None:
    curses.curs_set(0)
    stdscr.nodelay(True)
    stdscr.keypad(True)

    if curses.has_colors():
        curses.start_color()
        curses.use_default_colors()
        curses.init_pair(1, curses.COLOR_GREEN, -1)   # Corpo da cobra
        curses.init_pair(2, curses.COLOR_YELLOW, -1)  # Cabeca / Destaques
        curses.init_pair(3, curses.COLOR_RED, -1)     # Fruta / Bordas fatais
        curses.init_pair(4, curses.COLOR_CYAN, -1)    # Pilares / Moldura
        curses.init_pair(5, curses.COLOR_MAGENTA, -1) # Fase / Titulo
        curses.init_pair(6, curses.COLOR_WHITE, -1)   # Texto normal

    c_green = curses.color_pair(1) | curses.A_BOLD
    c_yellow = curses.color_pair(2) | curses.A_BOLD
    c_red = curses.color_pair(3) | curses.A_BOLD
    c_cyan = curses.color_pair(4) | curses.A_BOLD
    c_magenta = curses.color_pair(5) | curses.A_BOLD
    c_dim = curses.A_DIM

    player = ChiptunePlayer()
    state = GameState()
    fd = open_serial(port)
    rx_buf = b""

    # Solicita estado inicial (logo ao abrir e apos eventual auto-reset do Uno)
    sync_times = [time.time() + 0.15, time.time() + 1.8]

    try:
        while True:
            now = time.time()
            while sync_times and now >= sync_times[0]:
                sync_times.pop(0)
                try:
                    os.write(fd, b"Q")
                except OSError:
                    pass

            # 1. Leitura nao-bloqueante da Serial
            rlist, _, _ = select.select([fd], [], [], 0.02)
            if rlist:
                try:
                    chunk = os.read(fd, 1024)
                    if chunk:
                        rx_buf += chunk
                        while b"\n" in rx_buf:
                            raw_line, rx_buf = rx_buf.split(b"\n", 1)
                            state.parse_line(raw_line.decode("utf-8", errors="ignore"), player)
                except BlockingIOError:
                    pass

            # 2. Teclado do PC -> envia comandos para o Arduino
            key = stdscr.getch()
            if key != -1:
                if key in (ord("q"), ord("Q"), 27):
                    break
                elif key in (curses.KEY_UP, ord("w"), ord("W")):
                    os.write(fd, b"W")
                elif key in (curses.KEY_DOWN, ord("s"), ord("S")):
                    os.write(fd, b"S")
                elif key in (curses.KEY_LEFT, ord("a"), ord("A")):
                    os.write(fd, b"A")
                elif key in (curses.KEY_RIGHT, ord("d"), ord("D")):
                    os.write(fd, b"D")
                elif key in (ord(" "), 10, 13):
                    os.write(fd, b" ")
                elif key in (ord("m"), ord("M")):
                    os.write(fd, b"M")
                elif key in (ord("p"), ord("P")):
                    player.enabled = not player.enabled
                    stamp = time.strftime("%H:%M:%S")
                    msg = "Audio no PC ativado" if player.enabled else "Audio no PC silenciado"
                    state.events.appendleft(f"[{stamp}] {msg}")
                elif key in (ord("1"), ord("2"), ord("3")):
                    os.write(fd, bytes([key]))

            # 3. Renderizacao do Painel Arcade
            stdscr.erase()

            safe_addstr(stdscr, 0, 2, "╔══════════════════════════════════════════════════════════════╗", c_magenta)
            safe_addstr(stdscr, 1, 2, "║          🐍  SNAKEDUINO 16x4  —  PAINEL ARCADE AO VIVO       ║", c_magenta)
            safe_addstr(stdscr, 2, 2, "╚══════════════════════════════════════════════════════════════╝", c_magenta)

            status_txt = "ONLINE" if state.connected else "AGUARDANDO ARDUINO..."
            status_col = c_green if state.connected else c_yellow
            safe_addstr(stdscr, 3, 4, f"Porta: {port} [{status_txt}]", status_col)

            # Placar principal
            stage_str = f"FASE {state.stage}/5" if state.mode == "FASES" else " LIVRE  " if state.mode == "LIVRE" else " PAREDE "
            safe_addstr(
                stdscr, 5, 4,
                f"PONTOS: {state.score:02d}    🏆 RECORDE ({state.mode}): {state.best:02d}    MODO: [{state.mode}] ({stage_str})",
                c_yellow,
            )
            safe_addstr(
                stdscr, 6, 4,
                f"TAMANHO: {state.length:02d}   VELOCIDADE: [{speed_bar(state.delay)}] ({1000.0 / max(1, state.delay):.1f} passos/s)",
                c_cyan,
            )

            # Moldura do Tabuleiro 16x4 (cada celula = 3 caracteres de largura para proporcao fiel ao LCD)
            border_col = c_red if state.borders else c_cyan
            border_label = "BORDAS SOLIDA/FATAL" if state.borders else "BORDAS LIVRES (TELEPORTE)"
            safe_addstr(stdscr, 8, 4, f"┌{'───' * 16}┐  <- {border_label}", border_col)

            for y in range(4):
                safe_addstr(stdscr, 9 + y, 4, "│", border_col)
                for x in range(16):
                    ch = state.board[y * 16 + x]
                    cx = 5 + x * 3
                    if not state.in_game:
                        safe_addstr(stdscr, 9 + y, cx, " · ", c_dim)
                    elif ch == "O":
                        safe_addstr(stdscr, 9 + y, cx, "███", c_yellow)
                    elif ch == "o":
                        safe_addstr(stdscr, 9 + y, cx, "▓▓▓", c_green)
                    elif ch == "*":
                        safe_addstr(stdscr, 9 + y, cx, " ◆ ", c_red)
                    elif ch == "#":
                        safe_addstr(stdscr, 9 + y, cx, "▒▒▒", c_cyan)
                    else:
                        safe_addstr(stdscr, 9 + y, cx, " · ", c_dim)
                safe_addstr(stdscr, 9 + y, 5 + 16 * 3, "│", border_col)

            safe_addstr(stdscr, 13, 4, f"└{'───' * 16}┘", border_col)

            # Overlay de status do jogo
            if not state.in_game:
                safe_addstr(
                    stdscr, 14, 4,
                    "MENU: Setas Esq/Dir (ou 1/2/3) trocam Modo | ESPACO ou SELECT inicia!",
                    c_yellow,
                )
            elif state.paused:
                safe_addstr(stdscr, 14, 4, "⏸  JOGO PAUSADO — Aperte ESPACO ou SELECT no Shield para continuar", c_yellow)
            else:
                safe_addstr(stdscr, 14, 4, "🎮 EM JOGO — Setas / W-A-S-D ou botoes do LCD Shield!", c_green)

            # Status de som e controles
            ard_snd = "ON " if state.arduino_sound else "OFF"
            pc_snd = "ON " if player.enabled else "OFF"
            safe_addstr(
                stdscr, 16, 4,
                f"Audio Buzzer(A1): {ard_snd} [M]   |   Audio Caixa do PC: {pc_snd} [P]   |   Sair: [Q]",
                curses.color_pair(6),
            )

            # Log de eventos recentes
            safe_addstr(stdscr, 18, 4, "Eventos Recentes:", c_magenta)
            for idx, ev in enumerate(state.events):
                safe_addstr(stdscr, 19 + idx, 6, ev, c_dim if idx > 0 else curses.color_pair(6))

            stdscr.refresh()
    finally:
        os.close(fd)


def run_check_once(port: str, timeout_s: float = 3.0) -> int:
    """Modo de verificacao rapida da telemetria sem precisar abrir curses."""
    fd = open_serial(port)
    player = ChiptunePlayer()
    player.enabled = False
    state = GameState()
    buf = b""
    t0 = time.time()
    sent_q = False
    try:
        while (time.time() - t0) < timeout_s:
            if not sent_q and (time.time() - t0) > 1.7:
                os.write(fd, b"Q")
                sent_q = True
            r, _, _ = select.select([fd], [], [], 0.1)
            if r:
                chunk = os.read(fd, 1024)
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    state.parse_line(raw.decode("utf-8", errors="ignore"), player)
            if state.connected and len(state.board) == 64:
                print(
                    f"OK: Conectado em {port} | modo={state.mode} fase={state.stage} "
                    f"pts={state.score} rec={state.best} som={state.arduino_sound}"
                )
                return 0
        print(f"ERRO: Sem resposta de telemetria em {port} apos {timeout_s}s.", file=sys.stderr)
        return 1
    finally:
        os.close(fd)


def main() -> int:
    parser = argparse.ArgumentParser(description="Painel Arcade Ao Vivo do Snakeduino 16x4")
    parser.add_argument("-p", "--port", help="Porta serial (ex: /dev/ttyACM0)")
    parser.add_argument("--check", action="store_true", help="Testa conexao e telemetria e encerra")
    args = parser.parse_args()

    port = args.port or autodetect_port()
    if not port:
        print("Erro: Nenhum Arduino encontrado em /dev/ttyACM* ou /dev/ttyUSB*.", file=sys.stderr)
        return 1

    if args.check:
        return run_check_once(port)

    curses.wrapper(run_tui, port)
    return 0


if __name__ == "__main__":
    sys.exit(main())
