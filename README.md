# Iskra 🔥

**Iskra** (Russian for *"spark"*) is a small, fast, Python-like scripting language written in C with built-in 2D graphics (`gfx`), module support, and a one-command standalone `.exe` builder.(https://drive.google.com/file/d/1p8XL1uNKCQBZXLTrwJ8yQjvx5R3pDE-T/view?usp=sharing)

---

## ✨ Key Features

- **Clean Python-inspired syntax:** indentation-based blocks, `let` / `fn`, f-strings (`f"x = {x}"`), list/string slices, maps with dot-access (`m.key`), and closures.
- **Built-in 2D Graphics (`gfx`):** 36 ready-to-use functions for windows, shapes, text, colors, keyboard/mouse input, FPS control, and screenshots — zero external dependencies required.
- **Standalone `.exe` Builder:** compile any `.isk` script (along with all imported modules) into a single ~1.2 MB executable using `iskra --build`.
- **Module System:** split projects across multiple files with `import` (supports relative paths, `modules/` directory, and cycle protection).
- **Batteries Included:** 90 built-in functions covering math, C standard library helpers, file I/O (`read_file` / `write_file`), and OS commands.
- **Bytecode VM & GC:** custom stack-based virtual machine with mark-and-sweep garbage collection.

---

## 🚀 Quick Start

### 1. Download
Grab the latest pre-built Windows binary from the [Releases](https://github.com) page.

### 2. Hello World & Graphics in 12 Lines
Save this as `demo.isk`:

```python
gfx.init(640, 480, "Iskra Demo")
gfx.set_fps(60)

let x = 320.0
let y = 240.0

while not gfx.should_close():
    let dt = gfx.dt()
    if gfx.key("left"):  x -= 250 * dt
    if gfx.key("right"): x += 250 * dt
    if gfx.key("up"):    y -= 250 * dt
    if gfx.key("down"):  y += 250 * dt

    gfx.begin()
    gfx.clear(20, 22, 30)
    gfx.circle(x, y, 25, gfx.color(255, 90, 60))
    gfx.text(15, 15, "Use arrow keys to move!", 20, gfx.color(240, 240, 240))
    gfx.end()

gfx.close()
```

### 3. Run or Compile to `.exe`

```bash
# Run directly
iskra.exe demo.isk

# Build a standalone executable (~1.2 MB)
iskra.exe --build demo.isk -o demo.exe
```

---

## 🛠️ CLI Commands

| Command | Description |
| :--- | :--- |
| `iskra <file.isk> [args...]` | Run a script |
| `iskra -e "code" [args...]` | Evaluate inline code |
| `iskra --check <file.isk>` | Syntax & compile check without running |
| `iskra --build <file.isk> [-o app.exe]` | Build a standalone executable |
| `iskra` | Start interactive REPL (`:help`, `:quit`) |

---

## 📦 Modules Example

**`mathx.isk`**
```python
fn clamp(val, low, high):
    if val < low: return low
    if val > high: return high
    return val
```

**`main.isk`**
```python
import mathx

print(clamp(150, 0, 100)) # 100
```

---

## 📖 Documentation

Full language reference (keywords, operators, all 90 built-in functions, and `gfx` API) is available in [`docs/reference.md`](docs/reference.md).

---

## 📄 License

This project is licensed under the [MIT License](LICENSE).
