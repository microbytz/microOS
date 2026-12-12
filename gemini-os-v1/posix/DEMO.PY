print("MicroPython on Gemini OS")
squares = []
for i in range(1, 6):
    squares.append(i * i)
print("squares:", squares)

path = "/APPDATA/MPYDEMO.TXT"
with open(path, "w") as f:
    f.write("python file io works")
with open(path, "r") as f:
    print("file readback:", f.read())
print("demo complete")
