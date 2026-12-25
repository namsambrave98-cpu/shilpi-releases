# Shilpi and AI

There are two ways to work with an AI in Shilpi. Both use the same tools and the same
rules, and both work in the drawing and model that are open on the screen. For work without a window see [CLI.md](CLI.md).

- **From Claude Desktop, Claude Code or another AI app**, through `shilpi-mcp`, a small
  program beside Shilpi. It speaks MCP, the common way AI apps use other programs.
- **In Shilpi's own AI tab**, with your own key for Claude, or a model that runs on this
  computer (Ollama, LM Studio and others with an OpenAI-style address).

## Connect Claude Desktop (Windows)

1. Open Shilpi's folder and double-click **Shilpi for Claude.mcpb**. If Windows does not know
   the file, use *Settings > Extensions > Advanced settings > Install Extension* in Claude.
2. Press **Install** in Claude.
3. With Shilpi open, ask Claude something like "what is in my Shilpi model?". Shilpi asks
   whether Claude may connect. Press **Look and change** or **Only look**.

## Connect Claude Code

Run this once in a terminal, with the folder Shilpi is in:

```sh
claude mcp add --scope user shilpi -- "C:\path\to\Shilpi\bin\shilpi-mcp.exe"
```

Shilpi shows this line with the right folder filled in: *AI tab > Other apps > How to connect
Claude...*. Another AI app needs the same program as a local (stdio) MCP server, without arguments.

## Use the AI tab

*AI tab > Settings*: choose Claude and paste a key from the Claude Console, or choose a model on
this computer and its address. Then ask in **Ask**. **Stop** ends an answer at once.
A Claude key is billed by use to its owner's Console account; it is separate from a Claude plan.

## What an AI can do

Shilpi gives an AI three tools, so that they take little of what it can keep in mind:

| Tool | What it does |
|---|---|
| `get_model` | What is open: objects, layers, selection, levels, pages, the 2D drawing |
| `run_script` | Runs a short script: any 3D, 2D, BIM, layout, material or node-graph work, many steps in one go |
| `see_view` | A picture of any 3D view, of a page, or of the 2D drawing or a part of it |

It looks commands up from inside a script with `find('words')` when it needs them. docs/CLI.md
describes the scripts; the same ones run without a window with `shilpi-cli`.

## Without the window: headless slots

An AI app can also work on files that are not on the screen. `open_slot` opens a file, or an empty
model, in a slot with no window; `get_model`, `run_script` and `see_view` take the slot's number;
`close_slot` closes it, saving first when asked. Up to four slots work at once, each in a program
of its own, so a batch or a set of variations does not disturb what you are doing, and a crash in
one leaves the rest. `start_window` opens Shilpi when it is not open.

A slot has no person to ask, so it reads and writes files **only in the folders you name**:

```sh
claude mcp add --scope user shilpi -- "C:\path\to\Shilpi\bin\shilpi-mcp.exe" --files "D:\Jobs"
```

In Claude Desktop the folders are a setting of the extension. Without `--files` a slot can model and
look, but cannot touch any file. `--read-only` lets slots only look, `--slots 0` turns them off.

## Other AI apps

`shilpi-mcp --setup <app>` prints what to add, with the program's own path, for `claude-code`,
`claude-desktop`, `codex`, `gemini`, `vscode` (GitHub Copilot), `cursor` and `lmstudio` (a model
on this computer). Add `--files` to the same line to include it.

## What keeps it safe

- The connection stays on this computer and belongs to your Windows account. There is no
  network port, so no web page or other computer can reach it.
- Each program asks once before it connects. *AI tab > Other apps* lists the ones you allowed
  and takes a permission back.
- A script can do only what Shilpi's commands do. It cannot reach the network, other programs or your
  files, and it is stopped after 20 seconds.
- **Only look** means that: a script that would change something is taken back and refused.
- Every script is one **Undo**. If one line fails, the whole script is dropped. A script that worked on
  both sides is one Undo on the 3D screen and one on the 2D screen; the AI's own undo takes back both.
- Opening, saving, exporting and saving over a file asks in Shilpi every time; the new files of one
  script are one question. Nothing deletes a file, and network folders are refused. A file an AI opens
  gets a tab of its own.
- LISP, Python scripts and Python nodes cannot be run or changed from here.
- Names and texts in a model are passed on marked as data, so that a note in a file
  somebody sent you is not taken for an order. An AI can still be fooled; the questions above
  do not depend on it.
- The key is kept in Windows Credential Manager, never in a model, a settings file or a log. On
  Linux and macOS it is kept only until Shilpi closes.
- What the AI reads from the model goes to the AI service you use. A model on this computer
  sends it nowhere.

## Not yet

- Claude Desktop's one-click pack is made for Windows only; on a Mac or Linux use `--setup`.
- 3D pictures leave out dimension and note text, which the window draws on top.
- Models have to accept tools to be of use in the AI tab; small ones on this computer often do not.

## For developers

```
AI app -> shilpi-mcp ----> named pipe or Unix socket -> Desk -> Gate -> ToolBox -> document
                  \------> shilpi-cli serve (one per slot) -------------> ToolBox -> a file, no window
shilpi-cli --live ------> the same
AI tab (Chat) ------------------------------------------> Desk
shilpi-cli ----------------------------------------------------> ToolBox -> a file, no window
```

- `ai/` holds it all: `pipe` (the local connection, reusable by any helper), `mcp` (the protocol),
  `tool_list`, `toolbox*` (what the tools do), `js` (the script engine, QuickJS), `flat` (pictures of
  drawings and pages without a graphics card), `headless` (a file without a window), `gate` (who may do what), `desk` (one call at a time, on the window's own
  thread, waiting while a command is being typed), `chat`, `http`, `secrets`, and for work without a
  window `slots`, `serve`, `batch` and `child` (starting other programs).
- Every word in `tool_list.cpp` is sent with every conversation. Put help where `find()` shows it instead.
- `app/src/ai_screen.*` is the tab and the questions.
- `tools/try_mcp.py` drives `shilpi-mcp` as an AI app would, with no AI service.
- `shilpi-mcp` answers both the 2026-07-28 protocol and the older ones that start with `initialize`.
- Windows builds make `Shilpi for Claude.mcpb` beside the program (`mcp/CMakeLists.txt`).
