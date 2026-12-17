// DARTGFX.dart - Dart graphics demo: real Gemini window through the
// gemini JS bridge (_gemini.dart), plus a file write/read proof through
// gemini.readFile/writeFile (the practical stand-in for dart:io, which
// dart2js cannot compile).
import '_gemini.dart';

void main() {
  print('dartgfx: starting');

  final win = Gem.window(320, 260, 320, 210, 'Dart GFX');
  if (win == 0) {
    print('dartgfx: window create failed');
    return;
  }
  print('dartgfx: window created');

  Gem.fillRect(win, 0, 0, 320, 210, GemColor.blue);
  Gem.fillRect(win, 20, 20, 130, 65, GemColor.yellow);
  print('dartgfx: rects drawn');

  // diagonal of pixels via setPixel
  for (var i = 0; i < 110; i++) {
    Gem.pixel(win, 170 + i, 20 + i, GemColor.white);
  }
  print('dartgfx: pixels drawn');

  Gem.text(win, 24, 30, 'Dart!', GemColor.red);
  Gem.text(win, 24, 105, 'press any key', GemColor.white);
  print('dartgfx: text drawn');

  Gem.beep(880);
  Gem.sleep(200);
  Gem.beep(0);
  print('dartgfx: beep done');

  // File proof: write to /APPDATA (kernel sandbox), read back.
  const path = '/APPDATA/DARTTEST.TXT';
  final payload = 'dart wrote this at tick ' + Gem.ticks().toString();
  final wok = Gem.writeFile(path, payload);
  final back = Gem.readFile(path);
  print('dartgfx: file write=' + wok.toString() +
      ' read=' + (back == null ? 'null' : back.length.toString()));

  // bounded key poll (~110s max), same contract as tsgfx.ts
  var key = 0;
  final start = Gem.ticks();
  while (key == 0 && Gem.ticks() - start < 2000) {
    key = Gem.pollKey(win);
    Gem.sleep(50);
  }
  print('dartgfx: key ' + key.toString());
  print('dartgfx: done');
}
