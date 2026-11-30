package kotlin.jvm.internal;

// Minimal uJ-compatible stand-ins for the null-check / helper calls Kotlin's
// codegen sprinkles into every class. Null checks are no-ops: the tiny uJ
// runtime has no NPE machinery, and Kotlin code here is trusted anyway.
public class Intrinsics {
    public static void checkNotNullParameter(Object o, String n) {}
    public static void checkNotNull(Object o) {}
    public static void checkNotNull(Object o, String m) {}
    public static void checkNotNullExpressionValue(Object o, String m) {}
    public static void checkExpressionValueIsNotNull(Object o, String m) {}
    public static void checkReturnedValueIsNotNull(Object o, String m) {}
    public static void checkReturnedValueIsNotNull(Object o, String m, String n) {}
    public static void checkFieldIsNotNull(Object o, String m) {}
    public static void checkFieldIsNotNull(Object o, String m, String n) {}
    public static void checkParameterIsNotNull(Object o, String m) {}
    public static void throwNpe() {}
    public static boolean areEqual(Object a, Object b) {
        return a == null ? b == null : a.equals(b);
    }
    public static String stringPlus(String a, Object b) {
        StringBuilder sb = new StringBuilder();
        sb.append(a);
        sb.append(b == null ? "null" : b.toString());
        return sb.toString();
    }
    public static int compare(int a, int b) { return a < b ? -1 : (a > b ? 1 : 0); }
    public static int compare(long a, long b) { return a < b ? -1 : (a > b ? 1 : 0); }
}
