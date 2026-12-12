package gemini.os;

// Compile-time stub mirroring the native class registered inside JVM.ELF
// (posix/jvm.c). This .class is NEVER packed — at runtime the VM's native
// registration provides the implementation. Method signatures must match
// the native table exactly.
public class GemNative {

	public static int winCreateB(int x, int y, int w, int h, byte[] title){ return 0; }
	public static void fillRect(int win, int x, int y, int w, int h, int color){}
	public static void drawStringB(int win, int x, int y, byte[] s, int color){}
	public static void setPixel(int win, int x, int y, int color){}
	public static int pollKey(int win){ return 0; }
	public static void beep(int freq){}
	public static void sleepMs(int ms){}
	public static int ticks(){ return 0; }
}
