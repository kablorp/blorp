# Blorp for VS Code

A VS Code extension that starts `blorp lsp` and gives it every Blorp file. The
extension only starts the server. Every feature comes from the server, through
Microsoft's language client
([`vscode-languageclient`](https://www.npmjs.com/package/vscode-languageclient)
11.0.1):

- colours, from semantic tokens;
- diagnostics;
- Go to Definition, into the standard library too;
- Find All References;
- completion of the locals and parameters at the cursor, the names a module
  can write and its keywords, and after a dot a value's fields and calls, the
  names of a module alias or the variants of a union.

Library files open read-only under `blorp-library:` URIs, with their colours.
Editors built on VS Code, such as VSCodium or Cursor, run the extension the
same way.

## Install

The server is the `blorp` command, so the one the repository's
[README](../../README.md#install) installs is enough; the extension finds it
on `PATH`. The client comes from a checkout of the repository:

```sh
cd editor/vscode && npm ci
```

In VS Code, run **Developer: Install Extension from Location…** and choose
`editor/vscode`, then open your project's folder.

### Working on the server

Build the server from the checkout. `make` builds it at `-O2`; a `-O0` build,
which a release also is, answers several times more slowly:

```sh
make -C blorp compiler
```

Open the repository's folder: the extension starts `blorp/build/blorp` from
it when that file exists, before it looks on `PATH`. In a multi-root workspace
the first folder counts.

To try a change to the extension without installing it, open a window with it
loaded:

```sh
code --extensionDevelopmentPath=editor/vscode .
```

## Setting

**Blorp › Server: Path** (`blorp.server.path`) is the `blorp` binary to run as
`blorp lsp`.

- **Blank** means `blorp/build/blorp` in the workspace folder when it exists,
  else `blorp` on `PATH`.
- **A relative path with a directory part**, such as `build/blorp`, is taken
  from the workspace folder.
- **A bare name** is looked up on `PATH`.

Changing it restarts the server. If the server does not start, VS Code shows
the error, and the next change of the setting tries again.

## Known limits

The server's limits, which `docs/README.md` describes under "The language
server", apply:

- definitions inside a library file go nowhere, since a library file gets
  colours only;
- completion offers no locals and no members where checking stops before
  the cursor, as it does at an error earlier in the same function;
- inside a pure lambda or a concurrent task, completion may offer a resource
  or, in a task, a scoped callable that the closure may not capture, and its
  members; compiling reports it;
- uses in a module that imports the open file are not found.

## Test

```sh
cd editor/vscode && npm test
```

`test/run.js` runs `test/suite.js` in the installed VS Code, against a copy of
`test/fixture` and this checkout's `blorp/build/blorp`. It uses fresh user data
and extensions folders, and a VS Code window opens while it runs. It checks:

- colours in a user file and in a library file;
- Go to Definition, locally and into the library;
- the library file's text;
- Find All References;
- the definition on a declaration, which makes Cmd-click list references;
- completion on a blank line of a body, which lists the file's functions,
  `print` and `match`;
- completion after `Option.` while the file does not check, which lists
  `None` and `Some`;
- completion on a blank line of a body, which lists a parameter and an
  earlier local before the module's functions;
- typing `name.` on a new line in the middle of a pure function, where `name`
  is a `String`, which lists `length` as the snippet `length($0)` and no
  `print` call;
- a diagnostic, with its message and range;
- a restart when the server path changes, also after a failed start.

`VSCODE_BINARY` names another VS Code binary. The default is
`/Applications/Visual Studio Code.app/Contents/MacOS/Code`.
