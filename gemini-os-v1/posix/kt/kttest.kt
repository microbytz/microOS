// kttest.kt — Kotlin/JS smoke test for Gemini OS.
// Compiled host-side by kotlinc-js (IR backend, module-kind plain, es5) into a
// self-contained bundle, injected into /APPS, and executed by QuickJS.
data class Point(val x: Int, val y: Int)

fun main() {
    println("KT: hello from Kotlin on Gemini OS!")
    val squares = (1..8).map { it * it }
    println("KT: squares=$squares")
    val p = Point(3, 4)
    val dist = kotlin.math.sqrt((p.x * p.x + p.y * p.y).toDouble())
    println("KT: |Point(3,4)|=$dist")
    val words = listOf("one", "two", "three")
    println("KT: total=${words.sumOf { it.length }}")
    when (p.x) {
        3 -> println("KT: when-branch ok")
        else -> println("KT: when else")
    }
    println("KT: done")
}
