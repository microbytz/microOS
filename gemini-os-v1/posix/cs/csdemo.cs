// hellocs.cs — Gemini OS C# smoke-test demo.
// Mirrors the BASIC/MicroPython demos: console output, arithmetic/collections,
// file reading through the OS filesystem, exception handling, completion
// markers that tools/qemu_langtest.py can grep out of the serial log.
// NOTE: DNA corlib FileStream.Write is unimplemented — reading only.
using System;
using System.IO;

public class HelloCS {
    public static int Main(string[] args) {
        Console.WriteLine("csharp on gemini os");

        // arithmetic + loop, same shape as the python squares demo
        string squares = "";
        for (int i = 1; i <= 5; i++) {
            if (i > 1) squares = squares + ", ";
            squares = squares + (i * i).ToString();
        }
        Console.WriteLine("squares: " + squares);

        // string manipulation through the class library (no ToCharArray
        // in DNA corlib — reverse by index manually)
        string src = "gemini";
        string reversed = "";
        for (int i = src.Length - 1; i >= 0; i--) reversed = reversed + src[i];
        Console.WriteLine("reversed: " + reversed);

        // exception throwing + catching through the runtime
        try {
            int.Parse("not a number");
            Console.WriteLine("exception test broken");
        } catch (FormatException) {
            Console.WriteLine("exceptions work");
        }

        // file reading (write is unimplemented in DNA corlib)
        try {
            StreamReader r = File.OpenText("/README.TXT");
            string text = r.ReadToEnd();
            r.Close();
            Console.WriteLine("file len: " + text.Length.ToString());
        } catch (Exception ex) {
            Console.WriteLine("file io failed: " + ex.GetType().ToString());
        }

        // args echo — proves argv marshaling
        Console.WriteLine("argc: " + args.Length.ToString());

        Console.WriteLine("cs demo complete");
        return 0;
    }
}
