# Comments

Code documents itself through names. A comment is the exception, and it
says what the code cannot.

## Delete

- Restating the name or signature (`// Returns the width`).
- Narrating the steps of a function body.
- Explaining C++, the standard library or a platform API in general.
- History: "used to", "now", "previously", "new", "changed to".
- Why something was done: rationale, workarounds, choices that look odd.
- Notes to maintainers ("keep in step with", "don't change this").
- Private implementation detail in a public header.
- Section banners and dividers.

## Rename instead

When a comment explains a variable, a block or a number, give that thing a
name: extract a function, name a constant, or introduce a type. Then delete
the comment.

## Keep, in one or two lines

Only what helps a user of the code call it correctly: thread affinity,
which thread a callback runs on, lifetime and ownership, MRC
retain/release, units, reentrancy, call order ("before `X`").

## Headers

At most one line above a class or a public function, and only where the
name and signature leave a question open. No paragraphs above a class.

## Move

How a subsystem fits together and usage walkthroughs go in the module's
`README.md` (or a file under `Docs/`), not in source. Docs are for users
too: no history, no rationale.
Leave a pointer in the source only when a reader would not otherwise find
it.
