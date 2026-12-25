# Review follow-ups: an event keeps the fields of its parent class, and stronger tests

- Version: 1.43.1
- Entry: engine-review-followups
- Merge: 10
- Date: 2026-12-25
- Bump: patch

## Changed
- A `BE_EVENT` whose parent has `BE_CLASS` saves and loads the parent's fields; before, they were dropped. When both have a field of one name, JSON keeps the parent's value. Reflection code is generated again at the next configure.
- Tests: repeated cases are gone, and weak ones can now fail for what they name.
