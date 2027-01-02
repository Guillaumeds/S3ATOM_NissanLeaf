"""Puts the start-up film (serendipity.bin, made by tools/splash) into the firmware as it is, without turning a
1.5 MB file into source code. leaf_screen.h reads it between leaf_film_start and leaf_film_end."""
import hashlib
from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv

CONFIG_SCHEMA = cv.Schema({})
FILM = Path(__file__).resolve().parent / "serendipity.bin"


async def to_code(config):
    data = FILM.read_bytes()
    if data[:4] != b"FLM1":
        raise cv.Invalid(f"{FILM} is not a film")
    # the checksum makes the build notice a new film
    cg.add_global(cg.RawStatement(
        f"// film {hashlib.sha256(data).hexdigest()[:16]}, {len(data)} bytes\n"
        '__asm__(".pushsection .rodata.leaf_film,\\"a\\"\\n.balign 4\\n.global leaf_film_start\\nleaf_film_start:\\n'
        f'.incbin \\"{FILM.as_posix()}\\"\\n.global leaf_film_end\\nleaf_film_end:\\n.byte 0\\n.popsection\\n");'))
