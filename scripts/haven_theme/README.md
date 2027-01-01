# Haven themes

Each `make_<theme>.py` generates the textures and models of one theme into `assets/haven_<theme>`, which is built into
the mod. They use nothing from the game. The other scripts share code from `make_winter.py` and `shapes.py`. The Borg
theme's `sprites.dds` and winter's `flat_normal.dds` serve several themes. Run a script after changing it, and commit
the files it writes:

```sh
python3 -m venv .venv-haven
```

```sh
.venv-haven/bin/pip install -r scripts/haven_theme/requirements.txt
```

```sh
.venv-haven/bin/python scripts/haven_theme/make_winter.py
```

```sh
.venv-haven/bin/python scripts/haven_theme/make_borg.py
```

```sh
.venv-haven/bin/python scripts/haven_theme/make_bioluminescent.py
```

```sh
.venv-haven/bin/python scripts/haven_theme/make_desert.py
```

## Covers on buildings

The mod paints snow, plating, moss or sand on buildings, roads, rocks and plants itself, in `src/mod/haven/snow.cc`.
`bake.py` is the Python version the snow was made from. It is kept for trying out changes: the mod does not load its
output.

> [!IMPORTANT]
> Its output is repainted game artwork. Do not commit or share it.
