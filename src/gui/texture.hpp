#pragma once

#include "render/bitmap.hpp"

#include <d3d11.h>

// A rendered bitmap on the GPU, for ImGui::Image.
struct Texture
{
    ID3D11Texture2D* texture = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    int width = 0;
    int height = 0;
};

// Uploads bitmap (RGBA) into a new texture. Logs and returns false on failure.
bool texture_create(ID3D11Device* device, const Bitmap& bitmap, Texture& texture);

// Releases the texture; safe on an empty one.
void texture_destroy(Texture& texture);
