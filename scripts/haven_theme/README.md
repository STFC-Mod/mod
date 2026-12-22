# Haven winter theme

`make_winter.py` generates the textures and models of the winter theme into `assets/haven_winter`, which are built into
the mod. It uses nothing from the game. Run it after changing it, and commit the files it writes:

```sh
python3 -m venv .venv-haven
```

```sh
.venv-haven/bin/pip install -r scripts/haven_theme/requirements.txt
```

```sh
.venv-haven/bin/python scripts/haven_theme/make_winter.py
```

## Snow on buildings

The mod paints snow on buildings, roads, rocks and plants itself, in `src/mod/haven/snow.cc`. `bake.py` is the Python
version it was made from. It is kept for trying out changes: the mod does not load its output.

> [!IMPORTANT]
> Its output is repainted game artwork. Do not commit or share it.
