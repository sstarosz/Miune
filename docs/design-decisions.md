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
