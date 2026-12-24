@_cdecl("gemini_swift_main")
public func swiftMain() -> Int32 {
    var values: [Int32] = [1, 2, 3, 4, 5]
    for i in values.indices {
        values[i] *= values[i]
    }
    Gemini.write("SWIFT:sum=")
    Gemini.writePositive(values.reduce(0, +))
    Gemini.write("\n")
    return 0
}
