// _gemini.dart - Dart -> QuickJS gemini bridge (library, not an entry point;
// files starting with '_' are skipped by tools/build_dart.py).
//
// The QJS.ELF runtime exposes a global `gemini` JSObject (posix/qjs.c
// install_gemini) with the same GUI/file surface as the other language
// ports. dart:js_interop static interop binds each member to a global
// property path; calls resolve at run time, so no prelude is needed.
import 'dart:js_interop';

@JS('gemini.winCreate')
external JSNumber _jsWinCreate(
    JSNumber x, JSNumber y, JSNumber w, JSNumber h, JSString title);

@JS('gemini.fillRect')
external JSAny? _jsFillRect(JSNumber win, JSNumber x, JSNumber y,
    JSNumber w, JSNumber h, JSNumber color);

@JS('gemini.drawString')
external JSAny? _jsDrawString(
    JSNumber win, JSNumber x, JSNumber y, JSString s, JSNumber color);

@JS('gemini.setPixel')
external JSAny? _jsSetPixel(
    JSNumber win, JSNumber x, JSNumber y, JSNumber color);

@JS('gemini.pollKey')
external JSNumber _jsPollKey(JSNumber win);

@JS('gemini.beep')
external JSAny? _jsBeep(JSNumber freq);

@JS('gemini.sleepMs')
external JSAny? _jsSleepMs(JSNumber ms);

@JS('gemini.ticks')
external JSNumber _jsTicks();

@JS('gemini.readFile')
external JSString? _jsReadFile(JSString path);

@JS('gemini.writeFile')
external JSBoolean _jsWriteFile(JSString path, JSString data);

/// Color constants mirroring the other language ports.
class GemColor {
  static const int black = 0x000000;
  static const int white = 0xFFFFFF;
  static const int red = 0xFF0000;
  static const int green = 0x00FF00;
  static const int blue = 0x0000FF;
  static const int yellow = 0xFFFF00;
  static const int cyan = 0x00FFFF;
  static const int magenta = 0xFF00FF;
  static const int gray = 0x808080;
}

/// Dart-friendly wrapper over the gemini JS object.
class Gem {
  static int window(int x, int y, int w, int h, [String title = 'dart']) =>
      _jsWinCreate(x.toJS, y.toJS, w.toJS, h.toJS, title.toJS)
          .toDartDouble
          .round();

  static void fillRect(int win, int x, int y, int w, int h, int color) =>
      _jsFillRect(win.toJS, x.toJS, y.toJS, w.toJS, h.toJS, color.toJS);

  static void text(int win, int x, int y, String s, int color) =>
      _jsDrawString(win.toJS, x.toJS, y.toJS, s.toJS, color.toJS);

  static void pixel(int win, int x, int y, int color) =>
      _jsSetPixel(win.toJS, x.toJS, y.toJS, color.toJS);

  /// Drains pending key events; returns the first keycode or 0.
  static int pollKey(int win) => _jsPollKey(win.toJS).toDartDouble.round();

  static void beep(int freq) => _jsBeep(freq.toJS);

  static void sleep(int ms) => _jsSleepMs(ms.toJS);

  static int ticks() => _jsTicks().toDartDouble.round();

  /// null when the file can't be read (same contract as the JS API).
  static String? readFile(String path) => _jsReadFile(path.toJS)?.toDart;

  /// /APPDATA-only on the write path (kernel sandbox).
  static bool writeFile(String path, String data) =>
      _jsWriteFile(path.toJS, data.toJS).toDart;
}
