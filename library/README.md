# Shilpi BIM Library

Ready-made types for Shilpi's BIM mode (the Lapin add-on), installed separately.

| Folder or file | What it holds |
| --- | --- |
| `sources.json` | The licence list: every source's author, address and licence, and where sizes come from. |
| `catalogue/*.json` | The items, one pack a file. Sizes are in metres. |
| `build.py` | Refuses an item without an author, a source and an allowed licence; writes the credits; builds the packs with a running Lapin engine and reads each back. |

```sh
python3 library/build.py --check
python3 -m unittest discover -s library
```

The workflow **BIM library** builds the packs on GitHub and keeps them as the run's artifact.
Nothing is published.

## Using a pack by hand

In Lapin: **Manage → Project settings… → Type packs… → Import types…** for a `.lapintypes` file, and
**Manage → Profile libraries** for the steel `.lapinprofiles` file.

## Before design use

The column, beam and footing sizes are common starting sizes, not a structural design. Steel sizes come
from a secondary listing of IS 808, and stair limits from a secondary summary of the National Building
Code of India. Check both against the documents and local rules.
