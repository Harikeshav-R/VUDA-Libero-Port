#include <vulkan/vulkan.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(){
  VkApplicationInfo ai={VK_STRUCTURE_TYPE_APPLICATION_INFO,0,"caps",1,"x",1,VK_API_VERSION_1_3};
  VkInstanceCreateInfo ci={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,0,0,&ai};
  VkInstance in; if(vkCreateInstance(&ci,0,&in)){puts("no instance");return 1;}
  uint32_t n=0; vkEnumeratePhysicalDevices(in,&n,0); VkPhysicalDevice d[16]; vkEnumeratePhysicalDevices(in,&n,d);
  for(uint32_t i=0;i<n;i++){
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(d[i],&p);
    printf("DEV %u %s type=%d api=%u.%u.%u drv=0x%x\n",i,p.deviceName,p.deviceType,VK_VERSION_MAJOR(p.apiVersion),VK_VERSION_MINOR(p.apiVersion),VK_VERSION_PATCH(p.apiVersion),p.driverVersion);
    uint32_t q=0; vkGetPhysicalDeviceQueueFamilyProperties(d[i],&q,0); VkQueueFamilyProperties qf[16]; vkGetPhysicalDeviceQueueFamilyProperties(d[i],&q,qf);
    for(uint32_t k=0;k<q;k++) printf("  QF%u count=%u flags=%s%s%s%s\n",k,qf[k].queueCount,qf[k].queueFlags&1?"GFX ":"",qf[k].queueFlags&2?"COMPUTE ":"",qf[k].queueFlags&4?"XFER ":"",qf[k].queueFlags&8?"SPARSE":"");
    uint32_t e=0; vkEnumerateDeviceExtensionProperties(d[i],0,&e,0); VkExtensionProperties*ex=malloc(e*sizeof*ex); vkEnumerateDeviceExtensionProperties(d[i],0,&e,ex);
    const char*want[]={"VK_NVX_binary_import","VK_NV_cuda_kernel_launch","VK_KHR_shader_clock","VK_KHR_external_memory_fd","VK_KHR_buffer_device_address","VK_NV_device_diagnostics_config","VK_EXT_global_priority","VK_KHR_global_priority","VK_NV_low_latency2","VK_EXT_external_memory_host",0};
    for(int w=0;want[w];w++){int f=0;for(uint32_t x=0;x<e;x++)if(!strcmp(ex[x].extensionName,want[w]))f=1;printf("  EXT %-34s %s\n",want[w],f?"YES":"no");}
  }
  return 0;}
