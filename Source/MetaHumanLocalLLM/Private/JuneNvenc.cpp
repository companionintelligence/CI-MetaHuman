// Optional Linux game NVENC staging. Disabled unless explicitly requested.
#if defined(JUNE_NVENC_STAGE) && JUNE_NVENC_STAGE
#include "CoreMinimal.h"
#include "JuneProbe.h"
#include "CudaModule.h"
#include "NVENC.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeExit.h"

namespace JuneNvenc
{
static CUcontext Context = nullptr;
static PNVENCREGISTERRESOURCE RegisterArray = nullptr;
static PNVENCUNREGISTERRESOURCE Unregister = nullptr;
static FCriticalSection Mutex;
static TMap<NV_ENC_REGISTERED_PTR, CUdeviceptr> Buffers;
static uint64 Frames = 0;

// NVENC can read device pointers directly. Stage the Vulkan-exported CUDA
// array on the same GPU to avoid passing a transient image to its kernels.
static NVENCSTATUS NVENCAPI Register(void* Encoder, NV_ENC_REGISTER_RESOURCE* Input)
{
    if (!Input || Input->resourceType != NV_ENC_INPUT_RESOURCE_TYPE_CUDAARRAY)
        return RegisterArray(Encoder, Input);
    const auto& Cuda = FCUDAModule::CUDA();
    if (Cuda.cuCtxPushCurrent(Context) != CUDA_SUCCESS)
        return NV_ENC_ERR_INVALID_DEVICE;
    ON_SCOPE_EXIT { Cuda.cuCtxPopCurrent(nullptr); };
    CUDA_ARRAY_DESCRIPTOR Desc{};
    const CUresult Query = Cuda.cuArrayGetDescriptor(&Desc, static_cast<CUarray>(Input->resourceToRegister));
    if (Query != CUDA_SUCCESS || Desc.Format != CU_AD_FORMAT_UNSIGNED_INT8 ||
        Desc.Width * Desc.NumChannels != Input->pitch || Desc.Height < Input->height)
    {
        JUNE_PROBE(Error, TEXT("JUNE_NVENC layout cuda=%d width=%llu height=%llu nch=%u fmt=%d stride=%u"),
            int32(Query), uint64(Desc.Width), uint64(Desc.Height), Desc.NumChannels, int32(Desc.Format), Input->pitch);
        return NV_ENC_ERR_INVALID_PARAM;
    }
    CUDA_MEMCPY2D Copy{};
    Copy.srcMemoryType = CU_MEMORYTYPE_ARRAY;
    Copy.srcArray = static_cast<CUarray>(Input->resourceToRegister);
    Copy.dstMemoryType = CU_MEMORYTYPE_DEVICE;
    Copy.WidthInBytes = Input->pitch;
    Copy.Height = Desc.Height;
    CUresult Status = Cuda.cuMemAllocPitch(&Copy.dstDevice, &Copy.dstPitch, Copy.WidthInBytes, Copy.Height, 16);
    if (Status == CUDA_SUCCESS)
        Status = Cuda.cuMemcpy2D(&Copy);
    if (Status != CUDA_SUCCESS)
    {
        JUNE_PROBE(Error, TEXT("JUNE_NVENC copy cuda=%d"), int32(Status));
        if (Copy.dstDevice) Cuda.cuMemFree(Copy.dstDevice);
        return NV_ENC_ERR_INVALID_PARAM;
    }
    auto Linear = *Input;
    Linear.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR;
    Linear.resourceToRegister = reinterpret_cast<void*>(Copy.dstDevice);
    Linear.pitch = uint32(Copy.dstPitch);
    const NVENCSTATUS Result = RegisterArray(Encoder, &Linear);
    if (Result != NV_ENC_SUCCESS)
    {
        Cuda.cuMemFree(Copy.dstDevice);
        return Result;
    }
    Input->registeredResource = Linear.registeredResource;
    Input->pitch = Linear.pitch;
    FScopeLock Guard(&Mutex);
    Buffers.Add(Linear.registeredResource, Copy.dstDevice);
    if (++Frames == 1 || Frames == 120)
        JUNE_PROBE(Display, TEXT("JUNE_NVENC device staging frame=%llu width=%u height=%u stride=%u format=%u"),
            Frames, Input->width, Input->height, Input->pitch, uint32(Input->bufferFormat));
    return Result;
}

static NVENCSTATUS NVENCAPI Release(void* Encoder, NV_ENC_REGISTERED_PTR Resource)
{
    const NVENCSTATUS Result = Unregister(Encoder, Resource);
    CUdeviceptr Device = 0;
    if (Result == NV_ENC_SUCCESS)
    {
        FScopeLock Guard(&Mutex);
        Buffers.RemoveAndCopyValue(Resource, Device);
    }
    if (Device)
    {
        const auto& Cuda = FCUDAModule::CUDA();
        if (Cuda.cuCtxPushCurrent(Context) != CUDA_SUCCESS) return NV_ENC_ERR_INVALID_DEVICE;
        const CUresult Freed = Cuda.cuMemFree(Device);
        Cuda.cuCtxPopCurrent(nullptr);
        if (Freed != CUDA_SUCCESS) return NV_ENC_ERR_GENERIC;
    }
    return Result;
}

static void Configure()
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("MuseumStageNVENC"))) return;
    FCUDAModule* Module = FModuleManager::GetModulePtr<FCUDAModule>(TEXT("CUDA"));
    if (!Module || !Module->IsAvailable() || !(Context = Module->GetCudaContext())) return;
    // The installed Engine exposes the per-process SDK table by const ref.
    // Change it only before a visitor connects, in the standalone test game.
    auto& API = const_cast<FNVENC&>(FAPI::Get<FNVENC>());
    if (!API.IsValid() || RegisterArray) return;
    RegisterArray = API.nvEncRegisterResource;
    Unregister = API.nvEncUnregisterResource;
    API.nvEncRegisterResource = Register;
    API.nvEncUnregisterResource = Release;
    JUNE_PROBE(Display, TEXT("JUNE_NVENC staging enabled"));
}
static const FDelegateHandle Hook = FCoreDelegates::OnFEngineLoopInitComplete.AddStatic(&Configure);
}
#endif
