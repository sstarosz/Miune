# Design decisions

Why the API is the way it is, and what each choice gives up.

## A state acts as its value

**Decision:** a `State<T>` reads as a `const T&` and is written with `=`, `+=`, `-=`, `++` and
`--`. The words `value()`, `set()`, `update()` and `copy()` do the same where a word is clearer.

**Why**

- `count = count + 1` reads as normal C++, and needs no new word.
- Reading makes no copy. A copy of a large value is slow, so it has its own word, `copy()`.
- `value()` and not `get()`: `get()` makes a state look like a `std::unique_ptr`, which it is not.

**What it gives up**

- `auto now = count;` is a second handle to the same state, not its value.
- A line such as `count += 1` does not show that it redraws a part of the screen.
- A reference to the value is good only until the next write.

**Not chosen**

- Only words, as in `count.set(count.value() + 1)`: it shows that `count` is a state, but hides
  a simple sum.

## A name in the theme says what kind of value it is

**Decision:** the fonts of a `Theme` are `titleFont`, `bodyFont`, `labelFont` and `captionFont`.

**Why**

- `currentTheme().title` reads as the title of the theme or of the app, so as a string.
- The value is a `Font`: a family, a size and a weight.

**What it gives up**

- The names are longer. The font and the color of a text are given apart.

**Not chosen**

- `titleStyle`: it suggests that the color is in it too, but a theme has its text colors apart.
- `textStyle.title`: one more level to read, and `title` alone still says nothing.

## A state that other threads write is read with copy()

**Decision:** a `SharedState<T>` has `set()`, `update()` and `copy()`. It has no `value()`,
no `+=` and no `++`, and it never hands out a reference to its value.

**Why**

- Another thread may write the value at any moment, so a reference to it would not be safe.
- `copy()` says in the code what the read costs.

**What it gives up**

- A large value is copied for each read. A `SharedState<std::shared_ptr<const T>>` avoids it.

## A function that builds a part of the UI is a section

**Decision:** a function that returns an `Element` is called a section, in the docs, in error
messages and in the API: `Section(fn, args...)` places one that takes arguments.

**Why**

- It is what you say when you point at the screen: "look at this section", "this section is
  broken". `Column(Section(Thermometer, celsius))` reads like what is shown.
- One idea has one word. "Kept as long as the section is on the screen" is clear only when it
  is clear what a section is.
- "Widget" stays the word for what Miune provides, such as `Button` and `Slider`.

**What it gives up**

- In other UI tools a section is a visible group with a heading. A `Section` here draws nothing
  of its own, and a visible titled group needs another name, such as `Panel`.
- A single button or a whole screen is a section too, which is a wide use of the word.

**Not chosen**

- Component: the usual word in UI frameworks, but very generic. Many projects use it for a
  part of the logic, not of the UI.
- Composable: a word from one framework, and an adjective.

## A thread for the UI belongs to a section

**Decision:** an app runs slow or endless functions with `startSectionThread(f)` or
`prepareSectionThread(f)`, not with a thread of its own. The section owns the thread. The function
publishes values, and the UI thread takes each one over between two frames.

The names say what it costs and how long it lasts: a thread starts, and it is the section's.

**Why**

- `std::thread` in the place of `std::jthread` compiles, and ends the program when it is
  destroyed. An exception in either ends the program too.
- Only the UI thread changes the value that the screen shows, so `value()` can look at it
  without a copy or a lock, also in a button's action.

**What it gives up**

- `publish(value)` copies the value for each call, also when no frame shows it.
- The UI thread waits for the function when the section leaves the screen. One that never
  asks whether to return holds up the window. After 100 ms the error handler is told.
- Input that changes while the thread runs, such as a pause button, still needs a
  `SharedState`.

**Not chosen**

- `runInBackground` and `backgroundJob`: they hide that a thread starts.
- `threadWhileShown`: it sounds as if a minimized window ends the thread. It does not.
- `startThreadOnce`: "once" does not say when the thread ends.
- A plain `start()`: it stands in a button's action, far from the line that prepares the thread.
- Coroutines, for now: a dangling capture in one compiles. They could come later on top of this.
- `std::execution`: it is C++26, and Miune is C++23.

## What a section keeps belongs to its place in the code

```cpp
if (showDepth) {
    const auto depth = watch(12);
    text = std::format("Depth {} m, ", depth);
}
const auto speed = watch(5);   // stays 5
```

A section finds what `watch`, `store` and the like keep by the file, the line and the column of
the call. What a run does not reach is destroyed after it.

```cpp
int Boost() { return watch(0); }       // does not compile: Boost returns no Element

Column(Gauge(speed), Gauge(depth));    // an error at run time: one watch, twice in one run
Column(Section(Gauge, speed), Section(Gauge, depth));   // right
```

**Why**

- Found by the order of the calls, `depth` took the value of `speed`. An `if` is plain C++, so
  it should do what it says.
- An `if` around `watch` then acts as `If` around a section: what is inside goes when it turns
  off, a thread too.

**What it gives up**

- A value in an `if` starts again when the `if` turns on. To keep it, watch it above the `if`.
- A `watch` in a loop is an error. Each item needs a section.
- A helper cannot make a state and return it. The function that returns the `Element` watches it.
- The check reads the function's name as the compiler writes it, from
  `std::source_location`. A lambda does not tell what it returns, so it compiles there. For
  `store` only the check at run time works, as it has no room for the place of the call.

**Not chosen**

- The rule of React's hooks, never in an `if`, with an error at run time: it asks the reader to
  know how the library finds things.
- To tell two calls of a function apart by their order: when one of them is in an `if`, the
  other takes its value.
- A name for each `watch`: a name has to be kept in step by hand.
## If takes functions

**Decision:** each branch of `If` is a function, by name or as a lambda. A ready element does not
compile.

**Why**

- C++ computes the arguments of a call first. `If(ship, Text(ship->name))` reads `ship->name` also
  when there is no ship, and crashes. A function runs only when it is shown.
- `If(open, Details)` reads like the screen, and `Details` is a section like any other.

**What it gives up**

- A short text needs a lambda: `If(open, [] { return Text("Open"); })`.
- A lambda runs after the function around it has returned. `[&]` with a local variable compiles and
  then reads memory that is gone. The rule is the same as for actions: capture by value, or by
  reference what lives long enough.

**Not chosen**

- Refusing a lambda that captures by reference, which `std::is_standard_layout` shows on GCC, Clang
  and MSVC: a `const&` to something that lives long enough is a good capture.
- No `If`, only `open ? Section(Details) : Element::none()`: it is safe, but says less clearly that
  nothing is shown otherwise.

## A section gets copies of its arguments

**Decision:** `Section(fn, args...)` copies `args`, and does not compile when `fn` takes a `T&`.

**Why**

- A section can redraw later without its parent, when the variables of the parent are gone.
- A change through a `T&` would go to the copy and be lost without a word.

**What it gives up**

- A large argument is copied each time the parent redraws. A `State` or a `std::shared_ptr` is cheap
  to copy.
- `std::ref(x)` still passes a reference. `x` must then live as long as the section.
