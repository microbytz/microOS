package gemini.os;

// Pure-Java wrapper over GemNative — this class IS packed. Adds String
// convenience overloads and color constants. Mirrors the GeminiOS.dll C# API.
public class Gem {

	public static final int BLACK   = 0x000000;
	public static final int WHITE   = 0xFFFFFF;
	public static final int RED     = 0xFF0000;
	public static final int GREEN   = 0x00FF00;
	public static final int BLUE    = 0x0000FF;
	public static final int YELLOW  = 0xFFFF00;
	public static final int CYAN    = 0x00FFFF;
	public static final int MAGENTA = 0xFF00FF;
	public static final int GRAY    = 0x808080;

	public static int winCreate(int x, int y, int w, int h, String title){
		return GemNative.winCreateB(x, y, w, h, toBytes(title));
	}

	public static void drawString(int win, int x, int y, String s, int color){
		GemNative.drawStringB(win, x, y, toBytes(s), color);
	}

	// direct passthroughs
	public static void fillRect(int win, int x, int y, int w, int h, int color){
		GemNative.fillRect(win, x, y, w, h, color);
	}
	public static void setPixel(int win, int x, int y, int color){
		GemNative.setPixel(win, x, y, color);
	}
	public static int pollKey(int win){ return GemNative.pollKey(win); }
	public static void beep(int freq){ GemNative.beep(freq); }
	public static void sleepMs(int ms){ GemNative.sleepMs(ms); }
	public static int ticks(){ return GemNative.ticks(); }

	private static byte[] toBytes(String s){
		int n = s.length();
		byte[] b = new byte[n];
		for(int i = 0; i < n; i++) b[i] = (byte)s.charAt(i);
		return b;
	}
}
