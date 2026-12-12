import uj.lang.RT;
import gemini.os.Gem;

// Java graphics demo: opens a real Gemini window via gemini.os.Gem, draws,
// beeps, polls for a keypress with a bounded timeout. Console markers verify
// each stage in the serial log.
public class JGfx {

	private static void print(String s){

		int i, L = s.Xlen_();
		for(i = 0; i < L; i++) RT.consolePut((char)s.XbyteAt_(i));
	}

	private static void println(String s){ print(s); RT.consolePut('\n'); }

	private static String itoa(int v){

		byte[] buf = new byte[12];
		int i = buf.length;
		boolean neg = v < 0;
		if(neg) v = -v;
		do{ buf[--i] = (byte)('0' + v % 10); v /= 10; }while(v != 0);
		if(neg) buf[--i] = (byte)'-';
		byte[] s = new byte[buf.length - i];
		int j = 0;
		while(i < buf.length) s[j++] = buf[i++];
		return new String(s);
	}

	public static void main(){

		println("JGFX: starting");

		int win = Gem.winCreate(280, 200, 300, 200, "Java GFX");
		if(win == 0){
			println("JGFX: window create failed");
			return;
		}
		println("JGFX: window created");

		Gem.fillRect(win, 0, 0, 300, 200, Gem.BLUE);
		Gem.fillRect(win, 20, 20, 120, 60, Gem.YELLOW);
		println("JGFX: rects drawn");

		for(int i = 0; i < 100; i++) Gem.setPixel(win, 160 + i, 20 + i, Gem.WHITE);
		println("JGFX: pixels drawn");

		Gem.drawString(win, 24, 28, "Java window!", Gem.RED);
		Gem.drawString(win, 24, 100, "press any key", Gem.WHITE);
		println("JGFX: text drawn");

		Gem.beep(660);
		Gem.sleepMs(200);
		Gem.beep(0);
		println("JGFX: beep done");

		int key = 0;
		int start = Gem.ticks();
		// bounded poll — never hang a boot test (~2000 ticks = 110s max)
		while(key == 0 && Gem.ticks() - start < 2000){
			key = Gem.pollKey(win);
			Gem.sleepMs(50);
		}
		println("JGFX: key " + itoa(key));
		println("JGFX: done");
	}
}
