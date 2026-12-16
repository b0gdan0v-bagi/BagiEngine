# When a call is refused

## What a refusal says
<!-- keywords: refused call, error message, code, what to do, batch error -->

A refused call answers `code: message` and changes nothing. The message names what was wrong; a second line, when there is one, says what to do about the code. In a batch each refused call has its own code and message.

A script reports the same codes inside `path:line: code: message`, in the answer of a script write, in the script log and in the component's `error`.
