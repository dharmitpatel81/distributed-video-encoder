# Phase 2 — Multithreaded encoder

**Status: planned. Not implemented yet.**

## What I want to build

Encode several video chunks at the same time using a bounded thread pool. Keep results ordered by chunk index and wait for workers before merging or cleaning up.

## Concepts I need to understand

To fill in after learning the concepts, using my own explanation and examples.

## How my implementation works

Pending implementation. Record the real functions, data flow, and responsibilities here.

## Why I made these decisions

Record the alternatives considered and the reason for the final choice.

## Problems I faced and what I learned

Record observed problems, evidence, fixes, and remaining uncertainty.

## How I tested it

Record commands, expected results, actual results, and what the tests do not prove.
See the [phase completion criteria](../PLAN.md).

## How I would explain it in an interview

Write a short first-person explanation after completing this phase. Include the
problem, implementation, tradeoff, and verification. Do not describe planned work
as something I have already built.

## Revision questions

- What problem does this phase solve?
- What can fail, and how does my implementation respond?
- Why did I choose this design?
- What evidence shows it works?
- What limitations remain?

## Completion checklist

- [ ] Understand and explain the concepts.
- [ ] Agree on implementation scope.
- [ ] Implement and review the code.
- [ ] Pass the phase completion checks.
- [ ] Record findings and interview notes.
- [ ] Merge the PR and clean up the feature branch.
