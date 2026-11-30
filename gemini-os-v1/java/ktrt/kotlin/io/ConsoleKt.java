package kotlin.io;
import uj.lang.RT;
import uj.lang.MiniString;

public final class ConsoleKt {
    private ConsoleKt() {}

    private static void outs(String s) {
        MiniString m = (MiniString)(Object)s;
        int n = m.Xlen_();
        for (int i = 0; i < n; i++) RT.consolePut((char)m.XbyteAt_(i));
    }
    private static void nl() { RT.consolePut('\n'); }

    private static String i2s(long v) {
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
        if (d == 1.0/0.0) return "Infinity";
        if (d == -1.0/0.0) return "-Infinity";
        boolean neg = d < 0;
        if (neg) d = -d;
        long w = (long)d;
        double frac = d - w;
        StringBuilder sb = new StringBuilder();
        if (neg) sb.append("-");
        sb.append(i2s(w));
        sb.append(".");
        for (int k = 0; k < 6; k++) {
            frac *= 10;
            int digit = (int)frac;
            sb.append((char)('0' + digit));
            frac -= digit;
        }
        return sb.toString();
    }

    public static void println() { nl(); }
    public static void println(Object o) { outs(o == null ? "null" : o.toString()); nl(); }
    public static void println(boolean v) { outs(v ? "true" : "false"); nl(); }
    public static void println(byte v) { outs(i2s(v)); nl(); }
    public static void println(char v) { RT.consolePut(v); nl(); }
    public static void println(char[] v) { for (int i = 0; i < v.length; i++) RT.consolePut(v[i]); nl(); }
    public static void println(double v) { outs(d2s(v)); nl(); }
    public static void println(float v) { outs(d2s(v)); nl(); }
    public static void println(int v) { outs(i2s(v)); nl(); }
    public static void println(long v) { outs(i2s(v)); nl(); }
    public static void println(short v) { outs(i2s(v)); nl(); }

    public static void print(Object o) { outs(o == null ? "null" : o.toString()); }
    public static void print(boolean v) { outs(v ? "true" : "false"); }
    public static void print(byte v) { outs(i2s(v)); }
    public static void print(char v) { RT.consolePut(v); }
    public static void print(char[] v) { for (int i = 0; i < v.length; i++) RT.consolePut(v[i]); }
    public static void print(double v) { outs(d2s(v)); }
    public static void print(float v) { outs(d2s(v)); }
    public static void print(int v) { outs(i2s(v)); }
    public static void print(long v) { outs(i2s(v)); }
    public static void print(short v) { outs(i2s(v)); }
}
