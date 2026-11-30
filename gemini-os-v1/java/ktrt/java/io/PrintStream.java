package java.io;
import uj.lang.RT;
import uj.lang.MiniString;

// uJ PrintStream: char output goes through the VM's console hook.
// uJ Strings aren't JDK Strings, so reach Xlen_/XbyteAt_ by casting the
// reference to uj.lang.MiniString (String's real superclass in this VM).
public class PrintStream {

    private void outs(String s) {
        outsM((MiniString)(Object)s);
    }
    // uJ's native java.lang.Object has no toString(); every Object we print
    // here is really a java.lang.String, which is a MiniString subclass —
    // read chars straight off it.
    private void outsM(MiniString m) {
        int n = m.Xlen_();
        for (int i = 0; i < n; i++) RT.consolePut((char)m.XbyteAt_(i));
    }
    private void nl() { RT.consolePut('\n'); }

    private static String l2s(long v) {
        byte[] b = new byte[20];
        int i = b.length;
        boolean neg = v < 0;
        if (neg) v = -v;
        do { b[--i] = (byte)('0' + (int)(v % 10)); v /= 10; } while (v != 0);
        if (neg) b[--i] = (byte)'-';
        byte[] s = new byte[b.length - i];
        for (int j = 0; j < s.length; j++) s[j] = b[i + j];
        return new String(s);
    }

    private static String d2s(double d) {
        if (d != d) return "NaN";
        boolean neg = d < 0;
        if (neg) d = -d;
        if (d > 1e18) return neg ? "-Inf" : "Inf";
        long w = (long)d;
        double frac = d - w;
        StringBuilder sb = new StringBuilder();
        if (neg) sb.append("-");
        sb.append(l2s(w));
        sb.append(".");
        for (int k = 0; k < 6; k++) {
            frac *= 10;
            int digit = (int)frac;
            sb.append((char)('0' + digit));
            frac -= digit;
        }
        return sb.toString();
    }

    public void println() { nl(); }
    public void println(Object o) { if (o == null) outs("null"); else outsM((MiniString)(Object)o); nl(); }
    public void println(String s) { outs(s == null ? "null" : s); nl(); }
    public void println(boolean v) { outs(v ? "true" : "false"); nl(); }
    public void println(byte v) { outs(l2s(v)); nl(); }
    public void println(char v) { RT.consolePut(v); nl(); }
    public void println(char[] v) { for (int i = 0; i < v.length; i++) RT.consolePut(v[i]); nl(); }
    public void println(double v) { outs(d2s(v)); nl(); }
    public void println(float v) { outs(d2s(v)); nl(); }
    public void println(int v) { outs(l2s(v)); nl(); }
    public void println(long v) { outs(l2s(v)); nl(); }
    public void println(short v) { outs(l2s(v)); nl(); }

    public void print(Object o) { if (o == null) outs("null"); else outsM((MiniString)(Object)o); }
    public void print(String s) { outs(s == null ? "null" : s); }
    public void print(boolean v) { outs(v ? "true" : "false"); }
    public void print(byte v) { outs(l2s(v)); }
    public void print(char v) { RT.consolePut(v); }
    public void print(char[] v) { for (int i = 0; i < v.length; i++) RT.consolePut(v[i]); }
    public void print(double v) { outs(d2s(v)); }
    public void print(float v) { outs(d2s(v)); }
    public void print(int v) { outs(l2s(v)); }
    public void print(long v) { outs(l2s(v)); }
    public void print(short v) { outs(l2s(v)); }
    public void flush() {}
    public void close() {}
}
