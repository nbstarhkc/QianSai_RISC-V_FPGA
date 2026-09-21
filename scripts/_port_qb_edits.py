#!/usr/bin/env python3
"""Apply the three documented game-center porting edits to the quantum-burst
sources under game_center/firmware/qb (the branch's originals are otherwise
kept byte-for-byte). Idempotent."""
import io
from pathlib import Path

QB = Path(__file__).resolve().parent.parent / 'game_center' / 'firmware' / 'qb'


def rw(path, old, new):
    p = QB / path
    text = io.open(p, encoding='utf-8', newline='').read()
    if new in text:
        print('already patched:', path)
        return
    if '\r\n' in text:                      # the branch sources are CRLF
        old = old.replace('\n', '\r\n')
        new = new.replace('\n', '\r\n')
    assert old in text, (path, old[:60])
    io.open(p, 'w', encoding='utf-8', newline='').write(text.replace(old, new, 1))
    print('patched:', path)


# 1. game entry: run as a function the launcher can call, and stop when the
#    player asks to return to the game center.
rw('src/main.c',
   """// program entry

int main(bool _hardReset) {
  init(_hardReset);

  while (TRUE) {""",
   """// program entry

/* Game-center port note: the branch's `main` becomes an ordinary call so the
   launcher can run it inside its own scheduler, and the state machine stops as
   soon as the player asks to go back (Q / ESC in the launcher's unified
   input). Everything else below is the branch's original loop. */
int qbGameMain(bool _hardReset) {
  init(_hardReset);

  while (!qbShouldExit()) {""")

# 2. every inner state loop is driven by isGameState(), so an exit request has
#    to end that loop too or the player would stay inside the state.
rw('src/game/state.c',
   """bool isGameState(GameState _gameState) {
  return g_gameState == _gameState;
}""",
   """bool isGameState(GameState _gameState) {
  /* Game-center port note: an exit request ends whichever state loop is
     running, so Q returns to the launcher from any screen (main.c then sees
     qbShouldExit() and unwinds). */
  if (qbShouldExit()) {
    return FALSE;
  }

  return g_gameState == _gameState;
}""")

# 3. the menu waits on its own flag, not on isGameState().
rw('src/game/menu.c',
   """  while (!g_runMenuExit) {
    SPR_update();
    SYS_doVBlankProcess();
  }""",
   """  while (!g_runMenuExit && !qbShouldExit()) {
    SPR_update();
    SYS_doVBlankProcess();
  }""")
