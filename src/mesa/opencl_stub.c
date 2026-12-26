/*
 * Minimal OpenCL ICD/impl stub for HarmonyOS devices without an OpenCL driver.
 *
 * HarmonyOS's libvideoprocessingengine.z.so (via /vendor/lib64/libOpenCL.so)
 * calls SetupOpencl -> dlopen("libOpenCL_impl.so") -> clGetPlatformIDs.
 * On the stock Kirin vendor, libOpenCL_impl.so symlinked to libhvgr_v200.so
 * which depended on Kirin's /dev/hvgr0 and crashed with SIGSEGV at 0x0.
 *
 * Returning CL_PLATFORM_NOT_FOUND_KHR (-1001) with *num_platforms = 0 makes
 * libvideoprocessingengine fall back cleanly without OpenCL.
 */
#include <stddef.h>
#include <stdint.h>

#define CL_INVALID_VALUE -30
#define CL_DEVICE_NOT_FOUND -1
#define CL_PLATFORM_NOT_FOUND_KHR -1001

typedef int32_t cl_int;
typedef uint32_t cl_uint;
typedef uint64_t cl_bitfield;
typedef void *cl_platform_id;
typedef void *cl_device_id;
typedef void *cl_context;
typedef void *cl_command_queue;
typedef void *cl_mem;
typedef void *cl_program;
typedef void *cl_kernel;
typedef void *cl_event;
typedef void *cl_sampler;

cl_int clGetPlatformIDs(cl_uint num_entries, cl_platform_id *platforms, cl_uint *num_platforms)
{
    (void)num_entries;
    (void)platforms;
    if (num_platforms) {
        *num_platforms = 0;
    }
    return CL_PLATFORM_NOT_FOUND_KHR;
}

cl_int clIcdGetPlatformIDsKHR(cl_uint num_entries, cl_platform_id *platforms, cl_uint *num_platforms)
{
    return clGetPlatformIDs(num_entries, platforms, num_platforms);
}

cl_int clGetPlatformInfo(cl_platform_id p, cl_uint param, size_t sz, void *val, size_t *ret)
{
    (void)p; (void)param; (void)sz; (void)val;
    if (ret) *ret = 0;
    return CL_INVALID_VALUE;
}

cl_int clGetDeviceIDs(cl_platform_id p, cl_bitfield t, cl_uint n, cl_device_id *d, cl_uint *num)
{
    (void)p; (void)t; (void)n; (void)d;
    if (num) *num = 0;
    return CL_DEVICE_NOT_FOUND;
}

cl_int clGetDeviceInfo(cl_device_id d, cl_uint param, size_t sz, void *val, size_t *ret)
{
    (void)d; (void)param; (void)sz; (void)val;
    if (ret) *ret = 0;
    return CL_INVALID_VALUE;
}

void *clGetExtensionFunctionAddress(const char *funcname)
{
    (void)funcname;
    return NULL;
}

void *clGetExtensionFunctionAddressForPlatform(cl_platform_id p, const char *funcname)
{
    (void)p; (void)funcname;
    return NULL;
}

#define STUB_PTR(name) void *name(void) { return NULL; }
#define STUB_PTR_ERR(name) void *name(void *a, void *b, void *c, void *d, void *e, cl_int *err) { \
    (void)a; (void)b; (void)c; (void)d; (void)e; \
    if (err) *err = CL_INVALID_VALUE; \
    return NULL; \
}
#define STUB_INT(name) cl_int name(void) { return CL_INVALID_VALUE; }

STUB_PTR_ERR(clCreateContext)
STUB_PTR_ERR(clCreateContextFromType)
STUB_INT(clRetainContext)
STUB_INT(clReleaseContext)
STUB_INT(clGetContextInfo)
STUB_PTR(clCreateCommandQueue)
STUB_PTR(clCreateCommandQueueWithProperties)
STUB_INT(clRetainCommandQueue)
STUB_INT(clReleaseCommandQueue)
STUB_INT(clGetCommandQueueInfo)
STUB_PTR(clCreateBuffer)
STUB_PTR(clCreateBufferWithProperties)
STUB_PTR(clCreateSubBuffer)
STUB_PTR(clCreateImage)
STUB_PTR(clCreateImage2D)
STUB_PTR(clCreateImage3D)
STUB_PTR(clCreateImageWithProperties)
STUB_INT(clRetainMemObject)
STUB_INT(clReleaseMemObject)
STUB_INT(clGetSupportedImageFormats)
STUB_INT(clGetMemObjectInfo)
STUB_INT(clGetImageInfo)
STUB_INT(clSetMemObjectDestructorCallback)
STUB_PTR(clCreateSampler)
STUB_PTR(clCreateSamplerWithProperties)
STUB_INT(clRetainSampler)
STUB_INT(clReleaseSampler)
STUB_INT(clGetSamplerInfo)
STUB_PTR(clCreateProgramWithSource)
STUB_PTR(clCreateProgramWithBinary)
STUB_PTR(clCreateProgramWithBuiltInKernels)
STUB_PTR(clCreateProgramWithIL)
STUB_PTR(clCreateProgramWithILKHR)
STUB_INT(clRetainProgram)
STUB_INT(clReleaseProgram)
STUB_INT(clBuildProgram)
STUB_INT(clCompileProgram)
STUB_PTR(clLinkProgram)
STUB_INT(clUnloadCompiler)
STUB_INT(clUnloadPlatformCompiler)
STUB_INT(clGetProgramInfo)
STUB_INT(clGetProgramBuildInfo)
STUB_PTR(clCreateKernel)
STUB_INT(clCreateKernelsInProgram)
STUB_PTR(clCloneKernel)
STUB_INT(clRetainKernel)
STUB_INT(clReleaseKernel)
STUB_INT(clSetKernelArg)
STUB_INT(clGetKernelInfo)
STUB_INT(clGetKernelArgInfo)
STUB_INT(clGetKernelWorkGroupInfo)
STUB_INT(clGetKernelSubGroupInfo)
STUB_INT(clGetKernelSubGroupInfoKHR)
STUB_INT(clWaitForEvents)
STUB_INT(clGetEventInfo)
STUB_PTR(clCreateUserEvent)
STUB_INT(clRetainEvent)
STUB_INT(clReleaseEvent)
STUB_INT(clSetUserEventStatus)
STUB_INT(clSetEventCallback)
STUB_INT(clGetEventProfilingInfo)
STUB_INT(clFlush)
STUB_INT(clFinish)
STUB_INT(clEnqueueReadBuffer)
STUB_INT(clEnqueueReadBufferRect)
STUB_INT(clEnqueueWriteBuffer)
STUB_INT(clEnqueueWriteBufferRect)
STUB_INT(clEnqueueFillBuffer)
STUB_INT(clEnqueueCopyBuffer)
STUB_INT(clEnqueueCopyBufferRect)
STUB_INT(clEnqueueReadImage)
STUB_INT(clEnqueueWriteImage)
STUB_INT(clEnqueueFillImage)
STUB_INT(clEnqueueCopyImage)
STUB_INT(clEnqueueCopyImageToBuffer)
STUB_INT(clEnqueueCopyBufferToImage)
STUB_PTR(clEnqueueMapBuffer)
STUB_PTR(clEnqueueMapImage)
STUB_INT(clEnqueueUnmapMemObject)
STUB_INT(clEnqueueMigrateMemObjects)
STUB_INT(clEnqueueNDRangeKernel)
STUB_INT(clEnqueueTask)
STUB_INT(clEnqueueNativeKernel)
STUB_INT(clEnqueueMarker)
STUB_INT(clEnqueueMarkerWithWaitList)
STUB_INT(clEnqueueWaitForEvents)
STUB_INT(clEnqueueBarrier)
STUB_INT(clEnqueueBarrierWithWaitList)
STUB_INT(clCreateSubDevices)
STUB_INT(clCreateSubDevicesEXT)
STUB_INT(clRetainDevice)
STUB_INT(clRetainDeviceEXT)
STUB_INT(clReleaseDevice)
STUB_INT(clReleaseDeviceEXT)
STUB_PTR(clSVMAlloc)
STUB_PTR(clSVMAllocARM)
void clSVMFree(cl_context ctx, void *ptr) { (void)ctx; (void)ptr; }
void clSVMFreeARM(cl_context ctx, void *ptr) { (void)ctx; (void)ptr; }
STUB_INT(clEnqueueSVMFree)
STUB_INT(clEnqueueSVMFreeARM)
STUB_INT(clEnqueueSVMMemcpy)
STUB_INT(clEnqueueSVMMemcpyARM)
STUB_INT(clEnqueueSVMMemFill)
STUB_INT(clEnqueueSVMMemFillARM)
STUB_INT(clEnqueueSVMMap)
STUB_INT(clEnqueueSVMMapARM)
STUB_INT(clEnqueueSVMUnmap)
STUB_INT(clEnqueueSVMUnmapARM)
STUB_INT(clEnqueueSVMMigrateMem)
STUB_INT(clSetKernelArgSVMPointer)
STUB_INT(clSetKernelArgSVMPointerARM)
STUB_INT(clSetKernelExecInfo)
STUB_INT(clSetKernelExecInfoARM)
STUB_PTR(clCreateFromGLBuffer)
STUB_PTR(clCreateFromGLTexture)
STUB_PTR(clCreateFromGLTexture2D)
STUB_PTR(clCreateFromGLTexture3D)
STUB_PTR(clCreateFromGLRenderbuffer)
STUB_INT(clGetGLObjectInfo)
STUB_INT(clGetGLTextureInfo)
STUB_INT(clEnqueueAcquireGLObjects)
STUB_INT(clEnqueueReleaseGLObjects)
STUB_INT(clGetGLContextInfoKHR)
STUB_PTR(clCreateFromEGLImageKHR)
STUB_INT(clEnqueueAcquireEGLObjectsKHR)
STUB_INT(clEnqueueReleaseEGLObjectsKHR)
STUB_PTR(clCreateEventFromEGLSyncKHR)
STUB_PTR(clCreateEventFromGLsyncKHR)
STUB_INT(clTerminateContextKHR)
STUB_INT(clGetDeviceImageInfoQCOM)
STUB_PTR(clImportMemoryARM)
STUB_PTR(clCreatePipe)
STUB_INT(clGetPipeInfo)
STUB_INT(clGetDeviceAndHostTimer)
STUB_INT(clGetHostTimer)
STUB_INT(clSetDefaultDeviceCommandQueue)
STUB_INT(clSetProgramReleaseCallback)
STUB_INT(clSetProgramSpecializationConstant)
STUB_INT(clSetContextDestructorCallback)
