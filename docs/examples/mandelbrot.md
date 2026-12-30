# mandelbrot: draw a picture

`mandelbrot` draws the Mandelbrot set, or a small part of it, into an image file. The set holds the points that stay near the middle however often a simple formula is applied to them.

![The Mandelbrot set in black on dark blue: a large heart-shaped body, a round disc to its left, and many smaller discs around both, edged with fine violet branches.](mandelbrot.png)

`mandelbrot -w 900 full.ppm` drew this picture, which was then converted to PNG.

```cove
// mandelbrot.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::os;
import std::slice { Slice };
import std::string { Str, bytes_of };
import std::thread;
import std::types { int64_t, size_t, uint8_t };

// After this many steps, a point counts as part of the set.
static constexpr int64_t MOST_STEPS = 1000;

// Points that are computed together, one in each lane of a vector.
static constexpr size_t LANES = 8;

static constexpr int64_t DEFAULT_WIDTH = 1200;
static constexpr int64_t MOST_WIDTH = 30000;    // 1.8 GB of pixels

// A pixel of the image file.
struct Color {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
}

// What to draw, and where. All threads share it, and each takes the next
// row that nobody has.
struct Picture {
    double left;
    double top;
    double step;    // from one pixel to the next
    size_t width;
    size_t height;
    Slice<Color> pixels;
    atomic size_t next_row;
}

// The set is black. The longer a point outside took, the lighter it is.
static inline Color color_of(int64_t steps) {
    if (steps == MOST_STEPS) {
        return (Color){};
    }

    // From 0 to almost 256, and half of that at 24 steps
    int64_t light = steps * 256 / (steps + 24);

    return (Color){
        .red = (uint8_t)(light * light / 256),
        .green = (uint8_t)(light * light / 256 * light / 256),
        .blue = (uint8_t)(64 + light * 3 / 4),
    };
}

// Draws one row. No expression has both a product and a sum, which some
// processors would round once and others twice: the picture would differ.
[[cpu("x86-64-v4", "x86-64-v3")]]
static void draw_row(const Picture *picture, double top, Slice<Color> row) {
    double<8> lanes = { 0, 1, 2, 3, 4, 5, 6, 7 };
    double<8> offsets = lanes * picture.step;

    for (size_t start = 0; start < row.len; start += LANES) {
        double across = (double)start * picture.step;
        double<8> left = offsets + across + picture.left;
        double<8> x = {};
        double<8> y = {};
        int64_t<8> steps = {};

        for (int64_t i = 0; i < MOST_STEPS; i++) {
            double<8> xx = x * x;
            double<8> yy = y * y;
            double<8> xy = x * y;

            // -1 in each lane whose point is still within 2 of the middle
            int64_t<8> inside = xx + yy <= 4;

            if (inside == 0) {
                break;
            }

            steps -= inside;
            x = xx - yy + left;
            y = xy + xy + top;
        }

        for (size_t i = 0; i < LANES && start + i < row.len; i++) {
            row[start + i] = color_of(steps[i]);
        }
    }
}

impl thread::Task for Picture {
    // Draws rows until none is left.
    void run() {
        size_t width = self.width;
        size_t row = thread::fetch_add(&self.next_row, 1, thread::RELAXED);

        while (row < self.height) {
            double down = (double)row * self.step;
            Slice<Color> pixels = self.pixels[row * width:(row + 1) * width];
            draw_row(self, self.top - down, pixels);
            row = thread::fetch_add(&self.next_row, 1, thread::RELAXED);
        }
    }
}

// Draws the picture with a thread for each processor.
static Error draw(Picture *picture) {
    List<thread::Thread> helpers = {};
    defer helpers.free();
    size_t count = os::cpu_count();
    Error e = helpers.reserve(count);

    if (e.failed()) {
        return e;
    }

    // This thread is one of them. If another can't start, the rest do its work.
    for (size_t i = 1; i < count && !e.failed(); i++) {
        thread::Thread helper = {};
        helper, e = thread::spawn(picture);

        if (!e.failed()) {
            e = helpers.push(helper);
        }
    }

    picture.run();

    for (size_t i = 0; i < helpers.len(); i++) {
        helpers[i].join();
    }

    return (Error){};
}

// Writes the picture in the PPM format: a short text, then the pixels.
static Error save(const Picture *picture, Str path) {
    io::File *file, Error e = io::open_file(path, io::WRITE_BINARY);

    if (e.failed()) {
        return e;
    }

    file.printf("P6\n%zu %zu\n255\n", picture.width, picture.height);
    e = file.write(bytes_of<Color>(picture.pixels));
    Error closed = file.close();

    return e.failed() ? e : closed;
}

static int usage() {
    stderr.write_line("usage: mandelbrot [-w width] [-x middle] [-y middle] "
                      "[-z zoom] file");

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t width = DEFAULT_WIDTH;
    double x = -0.75;
    double y = 0;
    double zoom = 1;
    bool more = args.next(&arg);

    while (more && arg.is_option) {
        Str value, _ = args.value();
        Error e = {};

        if (arg.text == "-w") {
            width, e = fmt::parse_int(value);
        } else if (arg.text == "-x") {
            x, e = fmt::parse_double(value);
        } else if (arg.text == "-y") {
            y, e = fmt::parse_double(value);
        } else if (arg.text == "-z") {
            zoom, e = fmt::parse_double(value);
        } else {
            return usage();
        }

        if (e.failed()) {
            return usage();
        }

        more = args.next(&arg);
    }

    bool drawable = width >= 3 && width <= MOST_WIDTH && zoom > 0;

    if (!more || !drawable || args.rest().len > 0) {
        return usage();
    }

    // Without zoom, the picture is 3 wide and 2 high.
    double across = 3 / zoom;
    Picture picture = {
        .left = x - across / 2,
        .top = y + across / 3,
        .step = across / (double)width,
        .width = (size_t)width,
        .height = (size_t)width * 2 / 3,
    };

    List<Color> pixels = {};
    defer pixels.free();
    Error e = pixels.resize(picture.width * picture.height, (Color){});

    if (!e.failed()) {
        picture.pixels = pixels[:];
        e = draw(&picture);
    }

    if (!e.failed()) {
        e = save(&picture, arg.text);
    }

    if (e.failed()) {
        stderr.printf("mandelbrot: %.*s: %s\n",
                      (int)arg.text.len, arg.text.data, e.message());

        return 1;
    }

    return 0;
}
```

## Running it

```console
$ cove run mandelbrot.cove -w 300 set.ppm
$ head -n 2 set.ppm
P6
300 200
$ cksum set.ppm
4274285708 180015 set.ppm
$ cove run mandelbrot.cove -x -0.7435 -y 0.1314 -z 800 spiral.ppm
$ cove run mandelbrot.cove -w 300 /dev/full; echo $?
mandelbrot: /dev/full: No space left on device
1
```

The second picture shows a spiral at the edge of the set, 800 times larger. Most image viewers open a PPM file. The checksum that `cksum` prints first is the same on every machine. `/dev/full` acts like a full disk.

## Why it is built this way

- **Eight points are computed at once.** A `double<8>` holds one number for each of eight points side by side. On one core, a picture 1200 wide took 0.10 seconds of processor time on our machine, built with `--cflag -O2`. Computed point by point, it took 0.57.
- **On x86-64, `draw_row` is compiled three times.** `[[cpu]]` adds two copies for newer processors, and the program picks one when it runs. Without them, the same picture took 0.19 seconds. See [Copies per instruction set](../spec/7-18-copies-per-instruction-set.md).
- **Threads take one row at a time.** A row through the set takes far longer than one beside it, so equal shares would leave some threads idle. All threads share one task. If a thread cannot start, the others draw its rows.
- **There is no lock.** Each thread writes only the rows it took. Only the counter of the next row is shared, and it is atomic.
- **No expression has both a product and a sum.** Some processors compute the two in one instruction, which rounds once instead of twice. Clang uses it where both stand in one expression, and the picture would then differ between machines. That is why `xx`, `yy` and `xy` have lines of their own.

## Main modules used

- [std::thread](../std/thread.md): the threads, and the atomic counter.
- [std::os](../std/os.md#processors): `cpu_count`, for the number of threads.
- [std::io](../std/io.md): writing a binary file.
- [std::string](../std/string.md): `bytes_of`, for the pixels as bytes.
- [std::fmt](../std/fmt.md#parsing-numbers): reading the numbers of the options.
- [std::cli](../std/cli.md): the options and the file name.
