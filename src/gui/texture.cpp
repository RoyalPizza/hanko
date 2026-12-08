#include "gui/texture.hpp"

#include "log.hpp"

constexpr UINT BYTES_PER_PIXEL = 4;

bool texture_create(ID3D11Device* device, const Bitmap& bitmap, Texture& texture)
{
    texture_destroy(texture);
    if (bitmap.width <= 0 || bitmap.height <= 0)
    {
        return false;
    }

    D3D11_TEXTURE2D_DESC description = {};
    description.Width = (UINT)bitmap.width;
    description.Height = (UINT)bitmap.height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA data = {};
    data.pSysMem = bitmap.pixels.data();
    data.SysMemPitch = (UINT)bitmap.width * BYTES_PER_PIXEL;

    HRESULT result = device->CreateTexture2D(&description, &data, &texture.texture);
    if (FAILED(result))
    {
        log_error("can't create a %d x %d texture (0x%08lX)", bitmap.width, bitmap.height,
                  (unsigned long)result);
        texture.texture = nullptr;
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC view_description = {};
    view_description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    view_description.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view_description.Texture2D.MipLevels = 1;
    result = device->CreateShaderResourceView(texture.texture, &view_description, &texture.view);
    if (FAILED(result))
    {
        log_error("can't create a texture view (0x%08lX)", (unsigned long)result);
        texture.view = nullptr;
        texture_destroy(texture);
        return false;
    }

    texture.width = bitmap.width;
    texture.height = bitmap.height;
    return true;
}

void texture_destroy(Texture& texture)
{
    if (texture.view != nullptr)
    {
        texture.view->Release();
    }
    if (texture.texture != nullptr)
    {
        texture.texture->Release();
    }
    texture = Texture{};
}
