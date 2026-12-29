// Procedural livery textures and lettering for the built-in trains, ported
// from the Rust Open World mode (src/hst_livery.rs and src/builtin_livery.rs,
// main-rc 110c67de). Every image is generated in code with the stroke font in
// cab_glyphs.h; no third-party artwork is used.
#pragma once
#include "train_core.h"

namespace tcore {

// HST power car and Mk3 coach InterCity Swallow livery.
Img hst_livery_image();
Img mk3_livery_image();
Img hst_lettering_image(bool mirror);
Img hst_number_image(const char* number);
Img hst_text_image(const char* text, int r, int g, int b);

// Lettering and plates for the rebuilt built-in trains.
Img lettering_image(const char* text, int r, int g, int b, float shear);
Img number_image(const char* text, int r, int g, int b);
Img small_text_image(const char* text, int r, int g, int b);
Img number_plate_image(const char* text, int br, int bg, int bb, int fr, int fg, int fb);
Img data_panel_image(const char* heading, const char* number);
Img strip_text_image(const char* text, int br, int bg, int bb, int fr, int fg, int fb);

}  // namespace tcore
