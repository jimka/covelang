# timeit: time a command

`timeit` runs a command several times and prints how long the runs took. Use it to compare two programs, or two versions of one.

```cove
// timeit.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::fs;
import std::io;
import std::libc::math { sqrt };
import std::list { List };
import std::os;
import std::slice { Slice };
import std::sort;
import std::string { Str };
import std::time;
import std::types { int64_t, size_t };

// Enough for a first impression of a short command.
static constexpr int64_t DEFAULT_RUNS = 10;

// What the runs of a command took, in milliseconds.
struct Summary {
    double mean;
    double deviation;    // the standard deviation of a sample
    double min;
    double median;
    double max;
}

static int usage() {
    stderr.write_line("usage: timeit [-n runs] command [argument...]");
    stderr.write_line("runs is 2 or more, and 10 when left out");

    return 2;
}

// Sums up at least two times. Leaves them sorted.
static Summary summarize(Slice<time::Duration> times) {
    sort::sort(times);
    double sum = 0;

    for (size_t i = 0; i < times.len; i++) {
        sum += (double)times[i];
    }

    double mean = sum / (double)times.len;
    double squares = 0;

    for (size_t i = 0; i < times.len; i++) {
        double distance = (double)times[i] - mean;
        squares += distance * distance;
    }

    // With an even count, the median lies between the two in the middle.
    size_t middle = times.len / 2;
    double low = (double)times[(times.len - 1) / 2];
    double median = (low + (double)times[middle]) / 2;
    double unit = time::MILLISECOND;

    return (Summary){
        .mean = mean / unit,
        .deviation = sqrt(squares / (double)(times.len - 1)) / unit,
        .min = (double)times[0] / unit,
        .median = median / unit,
        .max = (double)times[times.len - 1] / unit,
    };
}

// Runs the command once for each time, without input or output.
// Returns false, after a message, when a run fails.
static (bool, Error) time_runs(Slice<const Str> command,
                               Slice<time::Duration> times) {
    io::Fd null, Error e = fs::open("/dev/null", io::READ_UPDATE);

    if (e.failed()) {
        return false, e;
    }

    defer (void)null.close();    // it holds nothing that could be lost
    os::Redirects quiet = { .input = null, .output = null };

    for (size_t i = 0; i < times.len; i++) {
        time::Instant start = time::Instant::now();
        os::Status status = {};
        status, e = os::run(command, &quiet);
        times[i] = start.elapsed();

        if (e.failed()) {
            return false, e;
        }

        if (!status.success()) {
            stderr.printf("timeit: run %zu ended with status %d\n",
                          i + 1, status.code());

            return false, e;
        }
    }

    return true, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t runs = DEFAULT_RUNS;
    bool more = args.next(&arg);

    if (more && arg.text == "-n") {
        Str value, _ = args.value();
        int64_t number, Error e = fmt::parse_int(value);

        if (e.failed() || number < 2) {
            return usage();
        }

        runs = number;
        more = args.next(&arg);
    }

    if (!more || arg.is_option) {
        return usage();
    }

    List<Str> command = {};
    defer command.free();
    List<time::Duration> times = {};
    defer times.free();
    Error e = command.push(arg.text);
    Slice<char *> rest = args.rest();

    for (size_t i = 0; i < rest.len && !e.failed(); i++) {
        e = command.push(rest[i].to_str());
    }

    if (!e.failed()) {
        e = times.resize((size_t)runs, 0);
    }

    bool done = false;

    if (!e.failed()) {
        done, e = time_runs(command[:], times[:]);
    }

    if (e.failed()) {
        stderr.printf("timeit: %.*s: %s\n",
                      (int)arg.text.len, arg.text.data, e.message());
    }

    if (!done) {
        return 1;
    }

    Summary took = summarize(times[:]);
    io::printf("%zu runs\n", times.len());
    io::printf("mean    %10.3f ms, deviation %.3f ms\n",
               took.mean, took.deviation);
    io::printf("min     %10.3f ms\n", took.min);
    io::printf("median  %10.3f ms\n", took.median);
    io::printf("max     %10.3f ms\n", took.max);

    // Some of the output may still wait to be written, or be lost.
    Error printed = stdout.flush();

    if (printed.failed()) {
        stderr.printf("timeit: standard output: %s\n", printed.message());

        return 1;
    }

    return 0;
}
```

## Running it

```console
$ cove run timeit.cove -n 5 sleep 0.05
5 runs
mean        51.836 ms, deviation 0.832 ms
min         50.895 ms
median      51.860 ms
max         52.768 ms
$ cove run timeit.cove false; echo $?
timeit: run 1 ended with status 1
1
$ cove run timeit.cove -n 2 true > /dev/full; echo $?
timeit: standard output: No space left on device
1
```

Your times will differ. Without `-n`, the command runs ten times. `/dev/full` acts like a full disk: `timeit` fails and says why, instead of losing the times in silence.

## Why it is built this way

- **The clock only goes forward.** `time::Instant` reads a clock that nobody can set. If the computer's date and time change during a run, the result is still right.
- **A run is the whole life of a process.** The time includes starting the program and waiting for its end. For a very short command, that is most of what you measure. To time a function instead of a program, write a [benchmark](../rationale/benchmarks.md).
- **The median stands beside the mean.** One slow run moves the mean, but hardly the median. When the two are far apart, a few runs were much slower or faster than the rest.
- **There is no shell in between.** The command is a list of words, which `os::run` hands to the program as they are. For a pipeline, start a shell yourself: `timeit sh -c 'ls | wc -l'`.
- **The runs are quiet, and must succeed.** Input and output are `/dev/null`, so the command neither waits for the keyboard nor fills the terminal. You still see its error messages. The first run that fails ends `timeit`, since the time of a failure is rarely the one you want.

## Main modules used

- [std::cli](../std/cli.md): the options, and the rest of the command line.
- [std::os](../std/os.md): running a program with its input and output redirected.
- [std::fs](../std/fs.md): opening `/dev/null`.
- [std::time](../std/time.md): `Instant` and `Duration`.
- [std::sort](../std/sort.md): the order that gives the least, the median and the most.
- [std::libc::math](../std/libc.md): `sqrt`, for the deviation.
