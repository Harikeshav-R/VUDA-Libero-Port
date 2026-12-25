// Does the driver expose Vulkan-CIG (CUDA joins a VkDevice via VK_NV_external_compute_queue)?
#include <vulkan/vulkan.h>
#include <cuda.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(){
  cuInit(0); int n=0; cuDeviceGetCount(&n);
  for(int i=0;i<n;i++){ CUdevice d; cuDeviceGet(&d,i); char nm[128]; cuDeviceGetName(nm,128,d);
    int a135=-1,a138=-1; CUresult r1=cuDeviceGetAttribute(&a135,(CUdevice_attribute)135,d); CUresult r2=cuDeviceGetAttribute(&a138,(CUdevice_attribute)138,d);
    printf("CUDA dev %d %s D3D12_CIG(135)=%d rc=%d VULKAN_CIG(138)=%d rc=%d\n",i,nm,a135,r1,a138,r2); }
  int drv=0; cuDriverGetVersion(&drv); printf("CUDA driver version %d\n",drv);
  VkApplicationInfo ai={VK_STRUCTURE_TYPE_APPLICATION_INFO,0,"c",1,"x",1,VK_API_VERSION_1_3};
  VkInstanceCreateInfo ci={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,0,0,&ai}; VkInstance in; if(vkCreateInstance(&ci,0,&in)){puts("no vk");return 1;}
  uint32_t k=0; vkEnumeratePhysicalDevices(in,&k,0); VkPhysicalDevice ds[8]; vkEnumeratePhysicalDevices(in,&k,ds);
  for(uint32_t i=0;i<k;i++){ VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(ds[i],&p); if(p.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) continue;
    uint32_t e=0; vkEnumerateDeviceExtensionProperties(ds[i],0,&e,0); VkExtensionProperties*ex=malloc(e*sizeof*ex); vkEnumerateDeviceExtensionProperties(ds[i],0,&e,ex);
    const char*w[]={"VK_NV_external_compute_queue","VK_NV_cuda_kernel_launch","VK_NVX_binary_import","VK_KHR_external_semaphore_fd","VK_KHR_external_memory_fd","VK_EXT_buffer_device_address","VK_KHR_buffer_device_address","VK_NV_device_generated_commands_compute",0};
    printf("VK %s\n",p.deviceName); for(int j=0;w[j];j++){int f=0;for(uint32_t x=0;x<e;x++)if(!strcmp(ex[x].extensionName,w[j]))f=1;printf("  %-44s %s\n",w[j],f?"YES":"no");}
    // dump every NV/NVX ext
    printf("  all NV*/NVX ext:"); for(uint32_t x=0;x<e;x++) if(!strncmp(ex[x].extensionName,"VK_NV",5)) printf(" %s",ex[x].extensionName+3); printf("\n"); }
  return 0; }
