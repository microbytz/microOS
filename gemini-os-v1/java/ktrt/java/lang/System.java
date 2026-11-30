package java.lang;
import java.io.PrintStream;

// Minimal System for uJ: Kotlin's println() codegen emits
// GETSTATIC java/lang/System.out, so a real PrintStream must exist here.
public final class System {
    public static PrintStream out = new PrintStream();
    private System() {}
}
