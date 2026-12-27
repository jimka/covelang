# Generics

A generic function or struct takes type parameters in angle brackets after its name, and a use names the types it is for, or, for a call, leaves out those its arguments decide. In place of a container written as a macro, or a function that takes `void *` and a size, write it once:

```cove
// box.cove
import std::types;

struct Stack<T> {
    T items[4];
    size_t count;
}

void push<T>(Stack<T> *s, T value) {
    s->items[s->count] = value;
    s->count++;
}

T top<T>(const Stack<T> *s) {
    return s->items[s->count - 1];
}

T max<T>(T a, T b, inline bool (*less)(T, T)) {
    return less(a, b) ? b : a;
}
```

```cove
import box { Stack };

Stack<int> s = {};
box::push(&s, 7);                                        // push<int>
int n = box::top(&s);                                    // top<int>: 7
const char *word = box::max("pear", "apple", less_str);  // max<const char *>
```

Cove makes one copy of `push` for each type it is used with, `box__push__int` here, and one struct per instance, `struct box__Stack__int`, so `Stack<int>` costs what a hand-written stack of `int` costs. A generic body is checked once, for every type at once: it can copy, assign, take the address of and take the size of a `T`, but not add or compare two of them, which is why `max` takes a `less` function; a bound lifts that, as [Bounds and operators](bounds-and-operators.md) shows. A type argument keeps its qualifiers, so `push<const int>(&s, 3)` is an error at the call, since `push` assigns to a `T`. `inline` on `less` gives each function passed there a copy of `max` of its own, `box__max__const_char_ptr__fn__main__less_str` here, so the C compiler can inline it however many functions a module passes; a variable passed there calls the shared copy. The rules are in [spec 8](../spec/8-generics.md).

These calls leave out their type arguments, which the arguments decide: `&s` is a `Stack<int> *`, so `T` is `int`, and the call is `box::push<int>(&s, 7)`, the same copy. A constant decides only where nothing else does, so `box::push(&s, 7)` takes its `T` from `&s`, and the constant must then keep its value in the type chosen: with `unsigned int u`, `box::max(u, -1, less_uint)` is an error, while `box::max<unsigned int>(u, -1, less_uint)` converts `-1` to `UINT_MAX` as C does. A call where no argument decides a type parameter, or where two arguments disagree, is an error that shows the call with its type arguments written. The rules are in [spec 8.3](../spec/8-generics.md#83-type-arguments).

A trailing type parameter may have a default, which a use that leaves it out takes. A pool whose count is 32 bits unless a use asks for more:

```cove
struct Pool<T, I = uint32_t> {
    T items[64];
    I count;
}

Pool<Item> small;               // Pool<Item, uint32_t>
Pool<Item, uint64_t> large;
```

A generic function's trailing type parameters take defaults the same way: with `size_t width<T, I = uint32_t>()`, `width<char>()` is `width<char, uint32_t>()`. The rules are in [spec 8.2](../spec/8-generics.md#82-generic-structs).

## Methods on generic structs

`impl<T> Stack<T>` gives every instance of a generic struct its methods. Its functions are generic too, and may take type parameters of their own, as `map` and `from` do:

```cove
// stack.cove
import std::types;

struct Stack<T> {
    T items[8];
    size_t count;
}

impl<T> Stack<T> {
    static Stack<T> new() {
        Stack<T> s = {};

        return s;
    }

    /**
     * A stack of one item. It calls the generic's own static function and a method, which an instance's impl may
     * hide.
     *
     * Parameters:
     * - `x`: the item.
     *
     * Returns:
     * - `Stack<T>`: the stack.
     */
    static Stack<T> of(T x) {
        Stack<T> s = Self::new();
        s.push(x);

        return s;
    }

    static Stack<T> from<U>(const U *items, size_t n, T (*conv)(U)) {
        Stack<T> s = Self::new();

        for (size_t i = 0; i < n; i++) {
            s.push(conv(items[i]));
        }

        return s;
    }

    void push(T x) {
        self.items[self.count++] = x;
    }

    T pop() {
        return self.items[--self.count];
    }

    /**
     * Takes the top item off the stack.
     *
     * Returns:
     * - `T`: the top item, or a zeroed item when the stack is empty.
     * - `bool`: true, or false when the stack is empty.
     */
    (T, bool) try_pop() {
        if (self.count == 0) {
            T none = {};

            return none, false;
        }

        return self.pop(), true;
    }

    Stack<U> map<U>(U (*f)(T)) {
        Stack<U> out = Stack<U>::new();

        for (size_t i = 0; i < self.count; i++) {
            out.push(f(self.items[i]));
        }

        return out;
    }
}
```

A method takes the impl's `T` from its receiver, a static function from the type arguments before `::`, and a function's own type arguments follow its name:

```cove
import stack { Stack };

Stack<int> s = Stack<int>::new();
s.push(4);
s.push(9);
Stack<double> h = s.map<double>(half);                    // h.items[1] is 4.5
Stack<char> c = Stack<char>::of('a');
int top, bool ok = s.try_pop();                           // 9, true
```

A typedef of an instance names the same static functions without the arguments: with `typedef Stack<int> IntStack;`, `IntStack::new()` is `Stack<int>::new()`.

A generic function may return several values like any other ([Return values](return-values.md)), as `try_pop` does.

An impl may also name one instance. Its functions belong to that instance only, and one named like a function of the generic impl takes its place for that instance, also inside the generic's own bodies and in every module, so with this impl in the program `Stack<char>::of('a')` above pushes twice:

```cove
impl Stack<int> {
    int total() {
        int sum = 0;

        for (size_t i = 0; i < self.count; i++) {
            sum += self.items[i];
        }

        return sum;
    }
}

impl Stack<char> {
    void push(char x) {
        self.items[self.count++] = x;
        self.items[self.count++] = x;
    }
}
```

`s.push(4)` calls the copy `stack__Stack__push__int`, and `s.total()` the one function of `impl Stack<int>`. The rules, including the signature a replacing function must keep, are in [spec 8.6](../spec/8-generics.md#86-generic-impls).

Next: [Bounds and operators](bounds-and-operators.md)
