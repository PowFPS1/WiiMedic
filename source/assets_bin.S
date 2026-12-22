/* the baked font and icons, see tools/bake_assets.py */
    .section .rodata
    .balign 32
    .globl assets_bin
assets_bin:
    .incbin "source/assets.bin"
    .balign 32

/* the menu music, see tools/bake_music.py */
    .globl music_bin
music_bin:
    .incbin "source/music.bin"
    .balign 32
