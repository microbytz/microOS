// ktjvm.kt — Kotlin/JVM smoke test for uJ on Gemini OS.
// Compiled host-side by kotlinc-jvm (-jvm-target 1.8, -Xstring-concat=inline,
// -Xlambdas=class), packed into KOTLIN.PAK, and executed by JVM.ELF (uJ).
// Features are limited to what the mini-RT supports: no stdlib collections,
// no lambdas — plain classes, ranges, when, arrays, string templates.

class Point(val x: Int, val y: Int) {
    fun len2(): Int = x * x + y * y
}

fun isqrt(n: Int): Int {
    var r = 0
    while ((r + 1) * (r + 1) <= n) r++
    return r
}

fun fib(n: Int): Int = if (n < 2) n else fib(n - 1) + fib(n - 2)

fun fibIter(n: Int): Int {
    var a = 0; var b = 1
    var i = 0
    while (i < n) { val t = a + b; a = b; b = t; i++ }
    return a
}

fun main() {
    println("KTJVM: hello from Kotlin on uJ!")

    var sum = 0
    for (i in 1..10) sum += i
    println("KTJVM: sum 1..10 = $sum")

    val p = Point(3, 4)
    println("KTJVM: Point(${p.x},${p.y}).len2=${p.len2()}")
    println("KTJVM: isqrt(26)=${isqrt(26)}")
    println("KTJVM: fibIter(12)=${fibIter(12)}")
    println("KTJVM: fib(12)=${fib(12)}")

    val arr = IntArray(5)
    for (i in arr.indices) arr[i] = i * i
    println("KTJVM: arr=[${arr[0]},${arr[1]},${arr[2]},${arr[3]},${arr[4]}]")

    val w = when (p.x) {
        3 -> "three"
        else -> "other"
    }
    println("KTJVM: when=$w")
    println("KTJVM: done")
}
