// The files that main/CMakeLists.txt embeds with EMBED_FILES, under the symbols
// that ESP-IDF gives them.

#define EMBED(name)                                                            \
  __asm__(".data\n"                                                            \
          ".globl _binary_" name "_z_start\n"                                  \
          ".globl _binary_" name "_z_end\n"                                    \
          "_binary_" name "_z_start:\n"                                        \
          ".incbin \"" ASSETS_DIR "/" name ".z\"\n"                            \
          "_binary_" name "_z_end:\n"                                          \
          ".byte 0\n"                                                          \
          ".text\n")

EMBED("guide_dice");
EMBED("guide_metal_plate");
EMBED("guide_blank_plate");
EMBED("korean_font");
