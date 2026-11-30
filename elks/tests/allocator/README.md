# Host segment-allocator regression test

Run from the repository root with Python 3 and a C99 host compiler:

```
python3 elks/tests/allocator/run.py
python3 elks/tests/allocator/run.py --sanitize
```

`CC` may select another compiler. Sanitizers require compiler/runtime support.
To demonstrate the original failure, save an unpatched `malloc.c` and run:

```
python3 elks/tests/allocator/run.py --source /path/to/unpatched-malloc.c --reproducer-only
```

The old allocator returns 15,680 bytes at C840:0000 for a 16,384-byte
1 KiB-aligned request. The regression expects 16,384 bytes and fails with a
nonzero exit status before the fix.

The runner extracts the actual core functions from `arch/i86/mm/malloc.c`,
uses the segment structure/flags from `include/linuxmt/mm.h`, and links the
actual `lib/list.c`. It does not maintain a separate allocator implementation.
Host heap allocation is zeroed and assumed successful; PM selector attachment
is stubbed out. Both 16-bit real-mode and 32-bit protected-mode paragraph
fields are exercised; this does not emulate the target ABI or a PM kernel.

Coverage includes all 64 alignment offsets for the selected and later
candidate, both free-list orders (8,192 combinations per mode), exact fits,
already-aligned blocks, a too-small remainder, unsatisfied requests, ordinary
best-fit allocation, reference counts and 20,000 deterministic allocation/free
operations per mode. Checks enforce exact allocated size, alignment, conserved
paragraph totals, nonoverlap, linked-list consistency and descriptor cleanup.

Heap exhaustion, selector failures, far-memory copying, syscalls and
near-maximum arithmetic wraparound are outside this focused regression suite.
Emulator and hardware checks remain necessary for kernel qualification.
