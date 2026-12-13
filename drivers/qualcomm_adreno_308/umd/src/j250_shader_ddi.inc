/* SPDX-License-Identifier: MIT
 * Included after the owning device registry/lock helpers. All DDI signatures
 * come directly from WDK8.1 d3dumddi.h through the function-table assignments.
 */
static HRESULT APIENTRY create_vertex_shader(HANDLE handle,D3DDDIARG_CREATEVERTEXSHADERFUNC *args,const UINT *code)
{
    UMD_DEVICE *d=device_acquire(handle);HRESULT status;
    if(args)args->ShaderHandle=NULL;
    if(!d)return E_INVALIDARG;
    status=args?J250UmdShaderCreate(d->Shaders,J250_D3D9_VERTEX,code,args->Size,&args->ShaderHandle):E_INVALIDARG;
    return device_release(d,status);
}
static HRESULT APIENTRY create_pixel_shader(HANDLE handle,D3DDDIARG_CREATEPIXELSHADER *args,const UINT *code)
{
    UMD_DEVICE *d=device_acquire(handle);HRESULT status;
    if(args)args->ShaderHandle=NULL;
    if(!d)return E_INVALIDARG;
    status=args?J250UmdShaderCreate(d->Shaders,J250_D3D9_PIXEL,code,args->CodeSize,&args->ShaderHandle):E_INVALIDARG;
    return device_release(d,status);
}
#define SHADER_HANDLE_DDI(name,operation,stage) \
static HRESULT APIENTRY name(HANDLE handle,HANDLE shader) \
{ UMD_DEVICE *d=device_acquire(handle);if(!d)return E_INVALIDARG; \
  return device_release(d,operation(d->Shaders,stage,shader)); }
SHADER_HANDLE_DDI(set_vertex_shader,J250UmdShaderBind,J250_D3D9_VERTEX)
SHADER_HANDLE_DDI(set_pixel_shader,J250UmdShaderBind,J250_D3D9_PIXEL)
SHADER_HANDLE_DDI(delete_vertex_shader,J250UmdShaderDelete,J250_D3D9_VERTEX)
SHADER_HANDLE_DDI(delete_pixel_shader,J250UmdShaderDelete,J250_D3D9_PIXEL)
#undef SHADER_HANDLE_DDI
#define SHADER_CONSTANT_DDI(name,type,values_type,stage,kind) \
static HRESULT APIENTRY name(HANDLE handle,const type *args,const values_type *values) \
{ UMD_DEVICE *d=device_acquire(handle);HRESULT status;if(!d)return E_INVALIDARG; \
  status=args?J250UmdShaderConstants(d->Shaders,stage,kind,args->Register,args->Count,values):E_INVALIDARG; \
  return device_release(d,status); }
SHADER_CONSTANT_DDI(vertex_constants,D3DDDIARG_SETVERTEXSHADERCONST,VOID,J250_D3D9_VERTEX,J250_UMD_FLOAT_CONSTANT)
SHADER_CONSTANT_DDI(vertex_constants_i,D3DDDIARG_SETVERTEXSHADERCONSTI,INT,J250_D3D9_VERTEX,J250_UMD_INT_CONSTANT)
SHADER_CONSTANT_DDI(vertex_constants_b,D3DDDIARG_SETVERTEXSHADERCONSTB,BOOL,J250_D3D9_VERTEX,J250_UMD_BOOL_CONSTANT)
SHADER_CONSTANT_DDI(pixel_constants,D3DDDIARG_SETPIXELSHADERCONST,FLOAT,J250_D3D9_PIXEL,J250_UMD_FLOAT_CONSTANT)
SHADER_CONSTANT_DDI(pixel_constants_i,D3DDDIARG_SETPIXELSHADERCONSTI,INT,J250_D3D9_PIXEL,J250_UMD_INT_CONSTANT)
SHADER_CONSTANT_DDI(pixel_constants_b,D3DDDIARG_SETPIXELSHADERCONSTB,BOOL,J250_D3D9_PIXEL,J250_UMD_BOOL_CONSTANT)
#undef SHADER_CONSTANT_DDI
static HRESULT APIENTRY create_vertex_declaration(HANDLE handle,D3DDDIARG_CREATEVERTEXSHADERDECL *args,
                                                 const D3DDDIVERTEXELEMENT *elements)
{
    UMD_DEVICE *d=device_acquire(handle);HRESULT status;
    if(args)args->ShaderHandle=NULL;
    if(!d)return E_INVALIDARG;
    status=args?J250UmdShaderDeclarationCreate(d->Shaders,args->NumVertexElements,elements,&args->ShaderHandle):E_INVALIDARG;
    return device_release(d,status);
}
static HRESULT APIENTRY set_vertex_declaration(HANDLE handle,HANDLE declaration)
{
    UMD_DEVICE *d=device_acquire(handle);if(!d)return E_INVALIDARG;
    return device_release(d,J250UmdShaderDeclarationBind(d->Shaders,declaration));
}
static HRESULT APIENTRY delete_vertex_declaration(HANDLE handle,HANDLE declaration)
{
    UMD_DEVICE *d=device_acquire(handle);if(!d)return E_INVALIDARG;
    return device_release(d,J250UmdShaderDeclarationDelete(d->Shaders,declaration));
}
static void shader_device_functions(D3DDDI_DEVICEFUNCS *f)
{
    f->pfnCreateVertexShaderFunc=create_vertex_shader;f->pfnCreatePixelShader=create_pixel_shader;
    f->pfnSetVertexShaderFunc=set_vertex_shader;f->pfnSetPixelShader=set_pixel_shader;
    f->pfnDeleteVertexShaderFunc=delete_vertex_shader;f->pfnDeletePixelShader=delete_pixel_shader;
    f->pfnSetVertexShaderConst=vertex_constants;f->pfnSetVertexShaderConstI=vertex_constants_i;
    f->pfnSetVertexShaderConstB=vertex_constants_b;
    f->pfnSetPixelShaderConst=pixel_constants;f->pfnSetPixelShaderConstI=pixel_constants_i;
    f->pfnSetPixelShaderConstB=pixel_constants_b;
    f->pfnCreateVertexShaderDecl=create_vertex_declaration;f->pfnSetVertexShaderDecl=set_vertex_declaration;
    f->pfnDeleteVertexShaderDecl=delete_vertex_declaration;
}

#ifdef J250_UMD_SHADER_TESTS
/* Test-only snapshot copies avoid handing a borrowed device pointer past the
 * registry lock. This function is absent from production DLL exports. */
HRESULT J250UmdTestShaderBinding(HANDLE handle,UINT stage,UINT slot,UINT words[4],UINT *binaryBytes)
{
    UMD_DEVICE *d=device_acquire(handle);
    const struct j250_ir3_binary *binary;
    const uint32_t (*constants)[4];
    HRESULT status;
    if(!d)return E_INVALIDARG;
    if(slot>=J250_D3D9_CONSTANT_SLOTS||!words||!binaryBytes)return device_release(d,E_INVALIDARG);
    status=J250UmdShaderBinding(d->Shaders,stage,&binary,&constants);
    if(SUCCEEDED(status)){memcpy(words,constants[slot],16u);*binaryBytes=binary->bytes;}
    return device_release(d,status);
}
#endif
