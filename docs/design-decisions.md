# Design decisions

Why the API is the way it is, and what each choice gives up.

## Work in the background belongs to a section

**Decision:** an app runs slow or endless work with `runInBackground(f)` or
`backgroundJob(f)`, not with a thread of its own. The section owns the thread. The function
publishes values, and the UI thread takes each one over between two frames.

**Why**

- `std::thread` in the place of `std::jthread` compiles, and ends the program when it is
  destroyed. An exception in either ends the program too.
- Only the UI thread changes the value that the screen shows, so `value()` can look at it
  without a copy or a lock, also in a button's action.

**What it gives up**

- `publish(value)` copies the value for each call, also when no frame shows it.
- The UI thread waits for the work when the section leaves the screen. Work that never
  asks whether to stop holds up the window.
- Input that changes while the work runs, such as a pause button, still needs a
  `SharedState`.

**Not chosen**

- Coroutines, for now: a dangling capture in one compiles. They could come later on top of this.
- `std::execution`: it is C++26, and Miune is C++23.
