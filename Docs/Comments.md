# Comments

Code documents itself through names. A comment is the exception, and it
says what the code cannot.

## Delete

- Restating the name or signature (`// Returns the width`).
- Narrating the steps of a function body.
- Explaining C++, the standard library or a platform API in general.
- History: "used to", "now", "previously", "new", "changed to".
- Private implementation detail in a public header.
- Section banners and dividers.

## Rename instead

When a comment explains a variable, a block or a number, give that thing a
name: extract a function, name a constant, or introduce a type. Then delete
the comment.

## Keep, in one or two lines

- Why: a workaround, an OS or driver quirk, a bug link, a choice that looks
  wrong but is deliberate.
- Contracts a caller would otherwise get wrong: thread affinity, which
  thread a callback runs on, lifetime and ownership, MRC retain/release,
  units, reentrancy, call order ("before `X`").

## Headers

At most one line above a class or a public function, and only where the
name and signature leave a question open. No paragraphs above a class.

## Move

How a subsystem fits together, design reasoning and usage walkthroughs go
in the module's `README.md` (or a file under `Docs/`), not in source.
Leave a pointer in the source only when a reader would not otherwise find
it.
