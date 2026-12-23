# Akriti and AI

There are two ways to work with an AI in Akriti. Both use the same tools and the same
rules, and both work in the model that is open on the screen.

- **From Claude Desktop, Claude Code or another AI app**, through `akriti-mcp`, a small
  program beside Akriti. It speaks MCP, the common way AI apps use other programs.
- **In Akriti's own AI tab**, with your own key for Claude, or a model that runs on this
  computer (Ollama, LM Studio and others with an OpenAI-style address).

## Connect Claude Desktop (Windows)

1. Open Akriti's folder and double-click **Akriti for Claude.mcpb**. If Windows does not know
   the file, use *Settings > Extensions > Advanced settings > Install Extension* in Claude.
2. Press **Install** in Claude.
3. With Akriti open, ask Claude something like "what is in my Akriti model?". Akriti asks
   whether Claude may connect. Press **Look and change** or **Only look**.

## Connect Claude Code

Run this once in a terminal, with the folder Akriti is in:

```sh
claude mcp add --scope user akriti -- "C:\path\to\Akriti\bin\akriti-mcp.exe"
```

Akriti shows this line with the right folder filled in: *AI tab > Other apps > How to connect
Claude...*. Another AI app needs the same program as a local (stdio) MCP server, without arguments.

## Use the AI tab

*AI tab > Settings*: choose Claude and paste a key from the Claude Console, or choose a model on
this computer and its address. Then ask in **Ask**. **Stop** ends an answer at once.
A Claude key is billed by use to its owner's Console account; it is separate from a Claude plan.

## What an AI can do

| Tool | What it does |
|---|---|
| `get_model`, `list_objects`, `get_objects` | Read the model: layers, objects, sizes, volumes, what is selected |
| `see_view` | A picture of any view, shaded, rendered, wireframe or X-ray |
| `find_commands`, `run_commands` | Akriti's own 3D commands, up to 200 in one step |
| `find_nodes`, `get_graph`, `edit_graph` | Read, build and change the node graph |
| `select_objects` | Select and zoom to objects |
| `undo_change` | Take back its own last change, never yours |
| `save_model`, `export_model`, `open_model` | Files, after you allow each one |

## What keeps it safe

- The connection stays on this computer and belongs to your Windows account. There is no
  network port, so no web page or other computer can reach it.
- Each program asks once before it connects. *AI tab > Other apps* lists the ones you allowed
  and takes a permission back.
- Every change is one **Undo**. If one command in a step fails, the whole step is dropped.
- Opening, saving, exporting and saving over a file asks in Akriti every time. There is no
  tool that deletes a file, and network folders are refused.
- Python scripts and Python nodes cannot be run or changed from here.
- Names and texts in a model are passed on marked as data, so that a note in a file
  somebody sent you is not taken for an order. An AI can still be fooled; the questions above
  do not depend on it.
- The key is kept in Windows Credential Manager, never in a model, a settings file or a log. On
  Linux and macOS it is kept only until Akriti closes.
- What the AI reads from the model goes to the AI service you use. A model on this computer
  sends it nowhere.

## Not yet

- The AI works on the 3D model and node graph, not on a Draft 2D drawing.
- Pictures leave out dimension and note text, which the window draws on top.
- Models have to accept tools to be of use in the AI tab; small ones on this computer often do not.

## For developers

```
AI app -> akriti-mcp -> named pipe or Unix socket -> Desk -> Gate -> ToolBox -> document
AI tab (Chat) ------------------------------------> Desk
```

- `ai/` holds it all: `pipe` (the local connection, reusable by any helper), `mcp` (the protocol),
  `tool_list`, `toolbox`, `gate` (who may do what), `desk` (one call at a time, on the window's own
  thread, waiting while a command is being typed), `chat`, `http`, `secrets`.
- `app/src/ai_screen.*` is the tab and the questions.
- `tools/try_mcp.py` drives `akriti-mcp` as an AI app would, with no AI service.
- `akriti-mcp` answers both the 2026-07-28 protocol and the older ones that start with `initialize`.
- Windows builds make `Akriti for Claude.mcpb` beside the program (`mcp/CMakeLists.txt`).
