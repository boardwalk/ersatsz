---
name: handling-variants
description: "2026-12-28: std::visit with a case for each type where every type of a variant must be handled, get_if where only some matter; lint does not check it"
metadata:
  type: feedback
---

Where every type of a `std::variant` must be handled, use `std::visit` with one overload for each type and no catch-all, so that a new type does not compile until it is handled. Where only one or two types matter, or the work is split on purpose (interface requests between the stages), use `std::get_if`.

**Why:** the user asked on 2026-12-28 whether `get_if` chains could miss a type. They could: the chains fell through silently, and the check of a turn's requests allowed what it did not know. They agreed to convert the chains that must be complete, and only those.

**How to apply:** long cases are member overloads (`FollowerWorld::apply`, `Host::handle`, `Host::run_command`), short ones a small struct of `operator()` (`ValuePusher`, `Objects::RequestChecker`). Never give the overloads the name of the function that takes the variant: a missing type would convert to the variant and call that function again, forever, instead of failing to compile. See [[typed-values]], [[catch-bugs-do-not-hide-them]].
