// Stroke font for painted cab dial faces, ported from the Rust Open World
// mode (src/hst_livery.rs glyph_strokes / glyph_advance, main-rc 110c67de).
#pragma once
#include <vector>
namespace cabglyph {
struct Pt { float x, y; };
typedef std::vector<Pt> Stroke;
inline void strokes(char c, std::vector<Stroke>& out) {
    switch (c) {
    case 'I': {
        { Stroke s = {{0.275f, 0.0f}, {0.275f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.12f, 1.0f}, {0.43f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.12f, 0.0f}, {0.43f, 0.0f}}; out.push_back(s); }
        return; }
    case 'N': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 1.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 0.0f}, {0.50f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.0f, 1.0f}, {0.14f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.0f, 0.0f}, {0.14f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.41f, 1.0f}, {0.55f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.41f, 0.0f}, {0.55f, 0.0f}}; out.push_back(s); }
        return; }
    case 'T': {
        { Stroke s = {{0.0f, 1.0f}, {0.55f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.275f, 1.0f}, {0.275f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.15f, 0.0f}, {0.40f, 0.0f}}; out.push_back(s); }
        return; }
    case 'E': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 1.0f}, {0.50f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 0.52f}, {0.42f, 0.52f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 0.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 1.0f}, {0.05f, 0.88f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 0.12f}}; out.push_back(s); }
        return; }
    case 'R': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 1.0f}, {0.40f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.40f, 1.0f}, {0.52f, 0.88f}}; out.push_back(s); }
        { Stroke s = {{0.52f, 0.88f}, {0.52f, 0.64f}}; out.push_back(s); }
        { Stroke s = {{0.52f, 0.64f}, {0.40f, 0.52f}}; out.push_back(s); }
        { Stroke s = {{0.40f, 0.52f}, {0.05f, 0.52f}}; out.push_back(s); }
        { Stroke s = {{0.28f, 0.52f}, {0.52f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.0f, 1.0f}, {0.14f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.0f, 0.0f}, {0.14f, 0.0f}}; out.push_back(s); }
        return; }
    case 'C': {
        { Stroke s = {{0.50f, 0.86f}, {0.38f, 0.98f}, {0.20f, 1.0f}, {0.08f, 0.86f}, {0.04f, 0.65f}, {0.04f, 0.35f}, {0.08f, 0.14f}, {0.20f, 0.0f}, {0.38f, 0.02f}, {0.50f, 0.14f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 0.86f}, {0.38f, 0.86f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 0.14f}, {0.38f, 0.14f}}; out.push_back(s); }
        return; }
    case 'Y': {
        { Stroke s = {{0.0f, 1.0f}, {0.275f, 0.50f}}; out.push_back(s); }
        { Stroke s = {{0.55f, 1.0f}, {0.275f, 0.50f}}; out.push_back(s); }
        { Stroke s = {{0.275f, 0.50f}, {0.275f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.15f, 0.0f}, {0.40f, 0.0f}}; out.push_back(s); }
        return; }
    case 'G': {
        { Stroke s = {{0.50f, 0.86f}, {0.38f, 0.98f}, {0.20f, 1.0f}, {0.08f, 0.86f}, {0.04f, 0.65f}, {0.04f, 0.35f}, {0.08f, 0.14f}, {0.20f, 0.0f}, {0.38f, 0.02f}, {0.50f, 0.16f}, {0.50f, 0.48f}, {0.30f, 0.48f}}; out.push_back(s); }
        return; }
    case 'u': {
        { Stroke s = {{0.06f, 0.65f}, {0.06f, 0.16f}}; out.push_back(s); }
        { Stroke s = {{0.06f, 0.16f}, {0.18f, 0.02f}, {0.34f, 0.02f}, {0.46f, 0.16f}}; out.push_back(s); }
        { Stroke s = {{0.46f, 0.0f}, {0.46f, 0.65f}}; out.push_back(s); }
        return; }
    case 'a': {
        { Stroke s = {{0.46f, 0.65f}, {0.46f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.46f, 0.55f}, {0.34f, 0.65f}, {0.16f, 0.65f}, {0.06f, 0.52f}, {0.06f, 0.34f}, {0.16f, 0.22f}, {0.34f, 0.22f}, {0.46f, 0.34f}}; out.push_back(s); }
        return; }
    case 'r': {
        { Stroke s = {{0.08f, 0.0f}, {0.08f, 0.65f}}; out.push_back(s); }
        { Stroke s = {{0.08f, 0.50f}, {0.22f, 0.64f}, {0.44f, 0.62f}}; out.push_back(s); }
        return; }
    case 'd': {
        { Stroke s = {{0.46f, 0.0f}, {0.46f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.46f, 0.55f}, {0.34f, 0.65f}, {0.16f, 0.65f}, {0.06f, 0.52f}, {0.06f, 0.34f}, {0.16f, 0.22f}, {0.34f, 0.22f}, {0.46f, 0.34f}}; out.push_back(s); }
        return; }
    case '0': {
        { Stroke s = {{0.275f, 1.0f}, {0.10f, 0.90f}, {0.04f, 0.70f}, {0.04f, 0.30f}, {0.10f, 0.10f}, {0.275f, 0.0f}, {0.45f, 0.10f}, {0.51f, 0.30f}, {0.51f, 0.70f}, {0.45f, 0.90f}, {0.275f, 1.0f}}; out.push_back(s); }
        return; }
    case '1': {
        { Stroke s = {{0.12f, 0.80f}, {0.30f, 1.0f}, {0.30f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.10f, 0.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case '2': {
        { Stroke s = {{0.05f, 0.82f}, {0.14f, 0.96f}, {0.30f, 1.0f}, {0.45f, 0.92f}, {0.50f, 0.76f}, {0.44f, 0.56f}, {0.05f, 0.0f}, {0.52f, 0.0f}}; out.push_back(s); }
        return; }
    case '3': {
        { Stroke s = {{0.05f, 0.86f}, {0.18f, 0.98f}, {0.38f, 1.0f}, {0.50f, 0.86f}, {0.50f, 0.66f}, {0.36f, 0.53f}, {0.20f, 0.53f}}; out.push_back(s); }
        { Stroke s = {{0.36f, 0.53f}, {0.50f, 0.40f}, {0.50f, 0.16f}, {0.38f, 0.02f}, {0.18f, 0.0f}, {0.05f, 0.14f}}; out.push_back(s); }
        return; }
    case '4': {
        { Stroke s = {{0.40f, 0.0f}, {0.40f, 1.0f}, {0.04f, 0.34f}, {0.54f, 0.34f}}; out.push_back(s); }
        return; }
    case '5': {
        { Stroke s = {{0.50f, 1.0f}, {0.10f, 1.0f}, {0.08f, 0.56f}, {0.24f, 0.63f}, {0.42f, 0.58f}, {0.50f, 0.40f}, {0.50f, 0.20f}, {0.40f, 0.05f}, {0.20f, 0.0f}, {0.05f, 0.10f}}; out.push_back(s); }
        return; }
    case '6': {
        { Stroke s = {{0.46f, 0.90f}, {0.32f, 1.0f}, {0.16f, 0.92f}, {0.06f, 0.68f}, {0.06f, 0.26f}, {0.16f, 0.06f}, {0.30f, 0.0f}, {0.44f, 0.10f}, {0.50f, 0.30f}, {0.44f, 0.50f}, {0.30f, 0.58f}, {0.16f, 0.50f}, {0.06f, 0.36f}}; out.push_back(s); }
        return; }
    case '7': {
        { Stroke s = {{0.05f, 1.0f}, {0.50f, 1.0f}, {0.24f, 0.0f}}; out.push_back(s); }
        return; }
    case '8': {
        { Stroke s = {{0.275f, 0.53f}, {0.12f, 0.63f}, {0.09f, 0.82f}, {0.275f, 1.0f}, {0.46f, 0.82f}, {0.43f, 0.63f}, {0.275f, 0.53f}}; out.push_back(s); }
        { Stroke s = {{0.275f, 0.53f}, {0.10f, 0.41f}, {0.05f, 0.20f}, {0.15f, 0.02f}, {0.275f, 0.0f}, {0.40f, 0.02f}, {0.50f, 0.20f}, {0.45f, 0.41f}, {0.275f, 0.53f}}; out.push_back(s); }
        return; }
    case '9': {
        { Stroke s = {{0.06f, 0.10f}, {0.20f, 0.0f}, {0.36f, 0.08f}, {0.46f, 0.32f}, {0.46f, 0.74f}, {0.36f, 0.94f}, {0.22f, 1.0f}, {0.08f, 0.90f}, {0.02f, 0.70f}, {0.08f, 0.50f}, {0.22f, 0.42f}, {0.36f, 0.50f}, {0.46f, 0.64f}}; out.push_back(s); }
        return; }
    case 'D': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.34f, 1.0f}, {0.50f, 0.84f}, {0.50f, 0.16f}, {0.34f, 0.0f}, {0.05f, 0.0f}}; out.push_back(s); }
        return; }
    case 'M': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.275f, 0.42f}, {0.50f, 1.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case 'P': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.40f, 1.0f}, {0.50f, 0.86f}, {0.50f, 0.64f}, {0.40f, 0.50f}, {0.05f, 0.50f}}; out.push_back(s); }
        return; }
    case 'H': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 0.0f}, {0.50f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 0.52f}, {0.50f, 0.52f}}; out.push_back(s); }
        return; }
    case 'S': {
        { Stroke s = {{0.50f, 0.86f}, {0.36f, 1.0f}, {0.16f, 1.0f}, {0.05f, 0.86f}, {0.05f, 0.66f}, {0.16f, 0.53f}, {0.36f, 0.48f}, {0.48f, 0.35f}, {0.50f, 0.15f}, {0.36f, 0.0f}, {0.16f, 0.0f}, {0.05f, 0.14f}}; out.push_back(s); }
        return; }
    case 'A': {
        { Stroke s = {{0.04f, 0.0f}, {0.275f, 1.0f}, {0.51f, 0.0f}}; out.push_back(s); }
        { Stroke s = {{0.13f, 0.34f}, {0.42f, 0.34f}}; out.push_back(s); }
        return; }
    case 'X': {
        { Stroke s = {{0.05f, 0.0f}, {0.50f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        return; }
    case 'L': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case 'O': {
        { Stroke s = {{0.275f, 1.0f}, {0.10f, 0.90f}, {0.04f, 0.70f}, {0.04f, 0.30f}, {0.10f, 0.10f}, {0.275f, 0.0f}, {0.45f, 0.10f}, {0.51f, 0.30f}, {0.51f, 0.70f}, {0.45f, 0.90f}, {0.275f, 1.0f}}; out.push_back(s); }
        return; }
    case 'F': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.50f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.05f, 0.52f}, {0.40f, 0.52f}}; out.push_back(s); }
        return; }
    case 'W': {
        { Stroke s = {{0.0f, 1.0f}, {0.14f, 0.0f}, {0.275f, 0.58f}, {0.41f, 0.0f}, {0.55f, 1.0f}}; out.push_back(s); }
        return; }
    case 'K': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.50f, 1.0f}, {0.05f, 0.44f}}; out.push_back(s); }
        { Stroke s = {{0.20f, 0.60f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case 'V': {
        { Stroke s = {{0.04f, 1.0f}, {0.275f, 0.0f}, {0.51f, 1.0f}}; out.push_back(s); }
        return; }
    case 'B': {
        { Stroke s = {{0.05f, 0.0f}, {0.05f, 1.0f}, {0.38f, 1.0f}, {0.48f, 0.88f}, {0.48f, 0.66f}, {0.38f, 0.53f}, {0.05f, 0.53f}}; out.push_back(s); }
        { Stroke s = {{0.38f, 0.53f}, {0.50f, 0.40f}, {0.50f, 0.15f}, {0.38f, 0.0f}, {0.05f, 0.0f}}; out.push_back(s); }
        return; }
    case 'U': {
        { Stroke s = {{0.05f, 1.0f}, {0.05f, 0.22f}, {0.15f, 0.03f}, {0.35f, 0.0f}, {0.45f, 0.10f}, {0.50f, 0.25f}, {0.50f, 1.0f}}; out.push_back(s); }
        return; }
    case 'J': {
        { Stroke s = {{0.40f, 1.0f}, {0.40f, 0.16f}, {0.30f, 0.0f}, {0.15f, 0.0f}, {0.05f, 0.16f}}; out.push_back(s); }
        return; }
    case 'Z': {
        { Stroke s = {{0.05f, 1.0f}, {0.50f, 1.0f}, {0.05f, 0.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case '/': {
        { Stroke s = {{0.08f, 0.0f}, {0.46f, 1.0f}}; out.push_back(s); }
        return; }
    case '-': {
        { Stroke s = {{0.10f, 0.5f}, {0.45f, 0.5f}}; out.push_back(s); }
        return; }
    case '.': {
        { Stroke s = {{0.25f, 0.02f}, {0.30f, 0.02f}}; out.push_back(s); }
        return; }
    case ':': {
        { Stroke s = {{0.25f, 0.72f}, {0.25f, 0.68f}}; out.push_back(s); }
        { Stroke s = {{0.25f, 0.28f}, {0.25f, 0.24f}}; out.push_back(s); }
        return; }
    case '!': {
        { Stroke s = {{0.25f, 1.0f}, {0.25f, 0.32f}}; out.push_back(s); }
        { Stroke s = {{0.25f, 0.08f}, {0.25f, 0.04f}}; out.push_back(s); }
        return; }
    case '(': {
        { Stroke s = {{0.40f, 1.0f}, {0.27f, 0.84f}, {0.20f, 0.62f}, {0.20f, 0.38f}, {0.27f, 0.16f}, {0.40f, 0.0f}}; out.push_back(s); }
        return; }
    case ')': {
        { Stroke s = {{0.12f, 1.0f}, {0.25f, 0.84f}, {0.32f, 0.62f}, {0.32f, 0.38f}, {0.25f, 0.16f}, {0.12f, 0.0f}}; out.push_back(s); }
        return; }
    case '+': {
        { Stroke s = {{0.10f, 0.5f}, {0.46f, 0.5f}}; out.push_back(s); }
        { Stroke s = {{0.28f, 0.68f}, {0.28f, 0.32f}}; out.push_back(s); }
        return; }
    case '=': {
        { Stroke s = {{0.10f, 0.62f}, {0.46f, 0.62f}}; out.push_back(s); }
        { Stroke s = {{0.10f, 0.38f}, {0.46f, 0.38f}}; out.push_back(s); }
        return; }
    case ',': {
        { Stroke s = {{0.26f, 0.10f}, {0.20f, -0.08f}}; out.push_back(s); }
        return; }
    case '>': {
        { Stroke s = {{0.10f, 0.86f}, {0.45f, 0.5f}, {0.10f, 0.14f}}; out.push_back(s); }
        return; }
    case '<': {
        { Stroke s = {{0.45f, 0.86f}, {0.10f, 0.5f}, {0.45f, 0.14f}}; out.push_back(s); }
        return; }
    case '_': {
        { Stroke s = {{0.04f, 0.0f}, {0.50f, 0.0f}}; out.push_back(s); }
        return; }
    case '&': {
        { Stroke s = {{0.48f, 0.0f}, {0.12f, 0.56f}, {0.12f, 0.82f}, {0.28f, 0.98f}, {0.42f, 0.82f}, {0.42f, 0.66f}, {0.10f, 0.30f}, {0.10f, 0.12f}, {0.26f, 0.0f}, {0.48f, 0.28f}}; out.push_back(s); }
        return; }
    case 'Q': {
        { Stroke s = {{0.28f, 1.0f}, {0.10f, 0.86f}, {0.04f, 0.62f}, {0.04f, 0.38f}, {0.10f, 0.14f}, {0.28f, 0.0f}, {0.46f, 0.14f}, {0.52f, 0.38f}, {0.52f, 0.62f}, {0.46f, 0.86f}, {0.28f, 1.0f}}; out.push_back(s); }
        { Stroke s = {{0.32f, 0.26f}, {0.54f, 0.0f}}; out.push_back(s); }
        return; }
    default: return;
    }
}
inline float advance(char c) {
    switch (c) {
    case 'I': return 0.62f;
    case '1': return 0.66f;
    case ' ': return 0.45f;
    case '.': return 0.35f;
    case '/': return 0.55f;
    default: return 0.78f;
    }
}
}  // namespace cabglyph
