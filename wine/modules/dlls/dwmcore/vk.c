/*
 * Arctic desktop composition engine for Android: composition on the GPU
 *
 * vk.c of the PC, without KMS and Wayland: every frame is drawn with the
 * phone's own Vulkan driver into an AHardwareBuffer that the application puts
 * on its Surface without a copy. Windows drawn by GDI are uploaded as
 * textures, where they changed. The effects of Windows 11 are drawn here:
 * rounded corners, shadows, the acrylic backdrop (the desktop behind a window
 * blurred, tinted and grained), windows zoomed and faded while they come and
 * go, and live thumbnails for DwmRegisterThumbnail.
 *
 * Images are R8G8B8A8, as Android's buffers are; GDI's pixels are B8G8R8A8
 * and change red and blue as they are sampled.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "winuser.h"
#include "wine/debug.h"
#include "wine/arctic_surface.h"

#include "compositor.h"
#include "vk_shaders.h"
#include "acrylic_noise.h"

WINE_DEFAULT_DEBUG_CHANNEL(dwm);

#define BLUR_LEVELS   4     /* halvings of the dual Kawase blur, at most */
#define BLUR_DEFAULT  3     /* ... and by default */
#define BLUR_OFFSET   2.0f
#define BLUR_MARGIN   64    /* what lies this far outside a window still blurs into its backdrop */
#define BLUR_CHAINS   4     /* backdrops of that many sizes keep their images */
#define FORMAT        VK_FORMAT_R8G8B8A8_UNORM
#define WAIT_NS       5000000000ull

enum { SAMPLER_LINEAR, SAMPLER_NEAREST, SAMPLER_MIP, SAMPLER_REPEAT, SAMPLER_COUNT };
enum { PIPE_TEXTURE, PIPE_COLOR, PIPE_ACRYLIC, PIPE_SHADOW, PIPE_OUTLINE, PIPE_DOWN, PIPE_UP, PIPE_COUNT };

/* shaders/common.glsl */
struct push
{
    float proj[4], rect[4], uv[4], clip[4], color[4];
    float radius, opacity, mode, pad;
    float half_px[2], key[2];  /* key: keyed above key[1] alone when key[0] is 1 */
};

struct texture
{
    struct texture  *next, **link;        /* every image of the device */
    VkImage          image;
    VkDeviceMemory   memory;
    VkImageView      view;                /* all its levels, to sample */
    VkImageView      level0;              /* the first one, to draw into: view itself when it is the only one */
    VkFramebuffer    framebuffer;
    VkDescriptorSet  sets[SAMPLER_COUNT];
    VkDescriptorPool set_pools[SAMPLER_COUNT];
    VkImageLayout    layout;
    int              width, height;
    uint32_t         levels;
    bool             mips_valid;          /* the smaller levels show what the first one does */
    bool             bgra;                /* GDI's pixels: red and blue change places as it is sampled */
};

struct staging
{
    struct staging *next;
    VkBuffer        buffer;
    VkDeviceMemory  memory;
    uint8_t        *map;
    VkDeviceSize    size, used;
};

struct set_pool
{
    struct set_pool *next;
    VkDescriptorPool pool;
};

static VkInstance       instance;
static VkPhysicalDevice physical;
static VkDevice         device;
static VkQueue          queue;
static uint32_t         queue_family;
static VkCommandPool    command_pool;
static VkCommandBuffer  setup_cmd, draw_cmd;  /* uploads of a frame, then its drawing */
static VkFence          fence;
static VkRenderPass     render_pass, clear_pass;  /* keeps what is in the image; clears it first */
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout pipeline_layout;
static VkPipeline       pipelines[PIPE_COUNT];
static VkSampler        samplers[SAMPLER_COUNT];
static VkPhysicalDeviceMemoryProperties memory_props;
static struct texture  *textures;
static struct staging  *stagings;
static struct set_pool *set_pools;
static struct texture **garbage;          /* freed while a frame that may use them is recorded or drawn */
static uint32_t         garbage_count, garbage_size;
static bool             compositing;      /* frames are composed here */
static int              max_size;
static struct texture  *screens[ARCTIC_HOST_BUFFERS];  /* what the application shows */

static PFN_vkGetAndroidHardwareBufferPropertiesANDROID get_buffer_properties;
static PFN_vkGetFenceFdKHR get_fence_fd;  /* NULL: frames are waited for */

/* the frame being recorded, and the one the GPU still draws: dwm does not
 * wait for it, the screen does */
static bool in_frame, pass_open, frame_pending;
static int  bound_pipeline;
static int  frame_done_fd = -1;           /* readable once it is drawn */

/* where the frame is drawn: a monitor's image, or a window's */
static struct
{
    struct texture *target;
    int             width, height;
    float           proj[4];              /* screen to clip space: xy * proj.xy + proj.zw */
} pass;

/* the levels of a backdrop's blur, kept for the sizes that come again */
static struct blur_chain
{
    int             width, height;
    struct texture *level[BLUR_LEVELS + 1];  /* from 1: the first halving */
    uint32_t        used;
} blur_chains[BLUR_CHAINS];
static uint32_t blur_clock;

static struct texture *capture_target;
static struct texture *noise_texture;     /* the acrylic's grain, uploaded on first use */

/**********************************************************************
 *          The first frames of a start
 *
 * A driver that hangs or takes dwm.exe down with it would leave a desktop
 * nobody can use, at every start. So a start is marked on the disk until
 * frames have been shown; a start that finds the mark of its own build
 * composes on the CPU, and takes the mark away for the next one.
 */

#define TRIAL_FRAMES 30

static char     trial_path[512];
static unsigned trial_frames;

static bool trial_begin(void)
{
    static const char build[] = __DATE__ " " __TIME__;
    const char *home = getenv( "HOME" );
    char text[64] = "";
    FILE *f;

    if (!home) return true;
    snprintf( trial_path, sizeof(trial_path), "%s/dwm-gpu-trial", home );
    if ((f = fopen( trial_path, "r" )))
    {
        if (!fgets( text, sizeof(text), f )) text[0] = 0;
        fclose( f );
        unlink( trial_path );
        if (!strcmp( text, build ))
        {
            MESSAGE( "dwm: composing on the GPU did not live through the last start: not this time\n" );
            trial_path[0] = 0;
            return false;
        }
    }
    return true;
}

/* before the first frame: a session ended before that says nothing about the driver */
static void trial_frame( bool drawn )
{
    FILE *f;

    if (!trial_path[0]) return;
    if (!drawn)
    {
        if (!trial_frames && (f = fopen( trial_path, "w" )))
        {
            fputs( __DATE__ " " __TIME__, f );
            fclose( f );
        }
        return;
    }
    if (++trial_frames < TRIAL_FRAMES) return;
    unlink( trial_path );
    trial_path[0] = 0;
}

/**********************************************************************
 *          Memory and images
 */

static uint32_t memory_type( uint32_t bits, VkMemoryPropertyFlags flags )
{
    for (uint32_t i = 0; i < memory_props.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (memory_props.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return UINT32_MAX;
}

static void texture_link( struct texture *t )
{
    t->next = textures;
    t->link = &textures;
    if (textures) textures->link = &t->next;
    textures = t;
}

static void texture_destroy( struct texture *t )
{
    for (int i = 0; i < SAMPLER_COUNT; i++)
        if (t->sets[i]) vkFreeDescriptorSets( device, t->set_pools[i], 1, &t->sets[i] );
    if (t->framebuffer) vkDestroyFramebuffer( device, t->framebuffer, NULL );
    if (t->level0 && t->level0 != t->view) vkDestroyImageView( device, t->level0, NULL );
    if (t->view) vkDestroyImageView( device, t->view, NULL );
    if (t->image) vkDestroyImage( device, t->image, NULL );
    if (t->memory) vkFreeMemory( device, t->memory, NULL );
    if (t->link)
    {
        *t->link = t->next;
        if (t->next) t->next->link = t->link;
    }
    free( t );
}

/* gone now, or once the frame that may draw with it is drawn */
static void texture_free( struct texture *t )
{
    if (!t) return;
    if (!in_frame && !frame_pending)
    {
        texture_destroy( t );
        return;
    }
    if (garbage_count == garbage_size)
    {
        uint32_t size = garbage_size ? garbage_size * 2 : 64;
        struct texture **list = realloc( garbage, size * sizeof(*list) );

        if (!list) return;  /* it stays until the device goes */
        garbage = list;
        garbage_size = size;
    }
    garbage[garbage_count++] = t;
}

static VkImageView image_view( const struct texture *t, uint32_t levels )
{
    VkImageViewCreateInfo info =
    {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = FORMAT,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1 },
    };
    VkImageView view = VK_NULL_HANDLE;

    if (t->bgra)
    {
        info.components.r = VK_COMPONENT_SWIZZLE_B;
        info.components.b = VK_COMPONENT_SWIZZLE_R;
    }
    if (vkCreateImageView( device, &info, NULL, &view ) != VK_SUCCESS) return VK_NULL_HANDLE;
    return view;
}

/* the image has its memory: what is left to sample it and to draw into it */
static bool texture_views( struct texture *t )
{
    if (!(t->view = image_view( t, t->levels ))) return false;
    t->level0 = t->levels > 1 ? image_view( t, 1 ) : t->view;
    return t->level0 != VK_NULL_HANDLE;
}

/* an image of ours: to upload to, to draw into, to sample and to read back */
static struct texture *texture_create( int width, int height, bool mips, bool bgra )
{
    VkImageCreateInfo info =
    {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = FORMAT,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    VkMemoryRequirements reqs;
    struct texture *t;

    if (width <= 0 || height <= 0 || width > max_size || height > max_size) return NULL;
    if (!(t = calloc( 1, sizeof(*t) ))) return NULL;
    if (mips) for (int m = max( width, height ); m > 1; m >>= 1) info.mipLevels++;
    t->width = width;
    t->height = height;
    t->levels = info.mipLevels;
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->bgra = bgra;
    if (vkCreateImage( device, &info, NULL, &t->image ) != VK_SUCCESS) goto failed;
    vkGetImageMemoryRequirements( device, t->image, &reqs );
    alloc.allocationSize = reqs.size;
    alloc.memoryTypeIndex = memory_type( reqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
    if (alloc.memoryTypeIndex == UINT32_MAX) alloc.memoryTypeIndex = memory_type( reqs.memoryTypeBits, 0 );
    if (alloc.memoryTypeIndex == UINT32_MAX) goto failed;
    if (vkAllocateMemory( device, &alloc, NULL, &t->memory ) != VK_SUCCESS) goto failed;
    if (vkBindImageMemory( device, t->image, t->memory, 0 ) != VK_SUCCESS) goto failed;
    if (!texture_views( t )) goto failed;
    texture_link( t );
    return t;

failed:
    {
        static unsigned int logged;
        if (logged++ < 8) ERR( "no %dx%d image\n", width, height );
    }
    texture_destroy( t );
    return NULL;
}

/* the image with one of the samplers, as a shader is given it */
static VkDescriptorSet texture_set( struct texture *t, int sampler )
{
    VkDescriptorSetAllocateInfo alloc =
    {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorSetCount = 1,
        .pSetLayouts = &set_layout,
    };
    VkDescriptorImageInfo image =
    {
        .sampler = samplers[sampler],
        .imageView = t->view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet write =
    {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &image,
    };
    struct set_pool *p;

    if (t->sets[sampler]) return t->sets[sampler];
    for (p = set_pools; p; p = p->next)
    {
        alloc.descriptorPool = p->pool;
        if (vkAllocateDescriptorSets( device, &alloc, &t->sets[sampler] ) == VK_SUCCESS) break;
        t->sets[sampler] = VK_NULL_HANDLE;
    }
    if (!p)
    {
        VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256 };
        VkDescriptorPoolCreateInfo info =
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
            .maxSets = 256,
            .poolSizeCount = 1,
            .pPoolSizes = &size,
        };

        if (!(p = calloc( 1, sizeof(*p) ))) return VK_NULL_HANDLE;
        if (vkCreateDescriptorPool( device, &info, NULL, &p->pool ) != VK_SUCCESS)
        {
            free( p );
            return VK_NULL_HANDLE;
        }
        p->next = set_pools;
        set_pools = p;
        alloc.descriptorPool = p->pool;
        if (vkAllocateDescriptorSets( device, &alloc, &t->sets[sampler] ) != VK_SUCCESS)
        {
            t->sets[sampler] = VK_NULL_HANDLE;
            return VK_NULL_HANDLE;
        }
    }
    t->set_pools[sampler] = p->pool;
    write.dstSet = t->sets[sampler];
    vkUpdateDescriptorSets( device, 1, &write, 0, NULL );
    return t->sets[sampler];
}

static VkAccessFlags layout_access( VkImageLayout layout )
{
    switch (layout)
    {
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:     return VK_ACCESS_TRANSFER_READ_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:     return VK_ACCESS_TRANSFER_WRITE_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: return VK_ACCESS_SHADER_READ_BIT;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    default: return 0;
    }
}

static void barrier( VkCommandBuffer cmd, struct texture *t, uint32_t level, uint32_t levels, VkImageLayout from,
                     VkImageLayout to, uint32_t from_family, uint32_t to_family )
{
    VkImageMemoryBarrier b =
    {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = layout_access( from ),
        .dstAccessMask = layout_access( to ),
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = from_family,
        .dstQueueFamilyIndex = to_family,
        .image = t->image,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, level, levels, 0, 1 },
    };

    vkCmdPipelineBarrier( cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0,
                          0, NULL, 0, NULL, 1, &b );
}

/* the whole image, for what comes next in cmd */
static void set_image_layout( VkCommandBuffer cmd, struct texture *t, VkImageLayout layout )
{
    if (t->layout == layout) return;
    barrier( cmd, t, 0, t->levels, t->layout, layout, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED );
    t->layout = layout;
}

/**********************************************************************
 *          Memory the CPU and the GPU both see: uploads and what is read back
 */

static void staging_destroy( struct staging *s )
{
    if (s->map) vkUnmapMemory( device, s->memory );
    if (s->buffer) vkDestroyBuffer( device, s->buffer, NULL );
    if (s->memory) vkFreeMemory( device, s->memory, NULL );
    free( s );
}

/* size bytes of a buffer, until the next frame begins */
static struct staging *staging_alloc( VkDeviceSize size, VkDeviceSize *offset )
{
    VkBufferCreateInfo info =
    {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    VkMemoryRequirements reqs;
    struct staging *s;
    void *map;

    size = (size + 15) & ~(VkDeviceSize)15;
    for (s = stagings; s; s = s->next)
    {
        if (s->size - s->used < size) continue;
        *offset = s->used;
        s->used += size;
        return s;
    }
    if (!(s = calloc( 1, sizeof(*s) ))) return NULL;
    info.size = s->size = max( size, (VkDeviceSize)16 << 20 );
    if (vkCreateBuffer( device, &info, NULL, &s->buffer ) != VK_SUCCESS) goto failed;
    vkGetBufferMemoryRequirements( device, s->buffer, &reqs );
    alloc.allocationSize = reqs.size;
    alloc.memoryTypeIndex = memory_type( reqs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT );
    if (alloc.memoryTypeIndex == UINT32_MAX)
        alloc.memoryTypeIndex = memory_type( reqs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
    if (alloc.memoryTypeIndex == UINT32_MAX) goto failed;
    if (vkAllocateMemory( device, &alloc, NULL, &s->memory ) != VK_SUCCESS) goto failed;
    if (vkBindBufferMemory( device, s->buffer, s->memory, 0 ) != VK_SUCCESS) goto failed;
    if (vkMapMemory( device, s->memory, 0, VK_WHOLE_SIZE, 0, &map ) != VK_SUCCESS) goto failed;
    s->map = map;
    s->next = stagings;
    stagings = s;
    *offset = 0;
    s->used = size;
    return s;

failed:
    ERR( "no %u MB of memory shared with the GPU\n", (unsigned int)(s->size >> 20) );
    staging_destroy( s );
    return NULL;
}

/* a new frame: all of it is free again, and of several buffers the largest stays */
static void staging_reset(void)
{
    struct staging *keep = stagings, *s, *next;

    for (s = stagings; s; s = s->next) if (s->size > keep->size) keep = s;
    for (s = stagings; s; s = next)
    {
        next = s->next;
        if (s != keep) staging_destroy( s );
    }
    if ((stagings = keep))
    {
        keep->next = NULL;
        keep->used = 0;
    }
}

/**********************************************************************
 *          Frames: what is recorded and given to the GPU
 */

/* the device is lost or takes no frame: the CPU composes from now on */
static void give_up( const char *why )
{
    MESSAGE( "dwm: %s: composing on the CPU\n", why );
    compositing = false;
}

static void end_pass(void)
{
    if (pass_open) vkCmdEndRenderPass( draw_cmd );
    pass_open = false;
}

static void send_releases(void);

/* what a frame used is let go once the GPU has drawn it */
static void frame_drawn(void)
{
    if (frame_done_fd >= 0) close( frame_done_fd );
    frame_done_fd = -1;
    frame_pending = false;
    vkResetCommandBuffer( setup_cmd, 0 );
    vkResetCommandBuffer( draw_cmd, 0 );
    for (uint32_t i = 0; i < garbage_count; i++) texture_destroy( garbage[i] );
    garbage_count = 0;
    send_releases();
}

/* the frame the GPU still draws, before anything else is recorded */
static bool wait_frame(void)
{
    struct pollfd pfd = { .fd = frame_done_fd, .events = POLLIN };
    int ret;

    if (!frame_pending) return true;
    while ((ret = poll( &pfd, 1, WAIT_NS / 1000000 )) == -1 && errno == EINTR) {}
    if (ret <= 0)
    {
        ERR( "the GPU did not draw a frame\n" );
        vkDeviceWaitIdle( device );
    }
    frame_drawn();
    if (ret <= 0 && compositing) give_up( "the GPU does not draw" );
    return ret > 0;
}

static bool begin_frame(void)
{
    VkCommandBufferBeginInfo begin =
    {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };

    if (in_frame || !wait_frame()) return false;
    staging_reset();
    if (vkBeginCommandBuffer( setup_cmd, &begin ) != VK_SUCCESS) return false;
    if (vkBeginCommandBuffer( draw_cmd, &begin ) != VK_SUCCESS)
    {
        vkEndCommandBuffer( setup_cmd );
        return false;
    }
    in_frame = true;
    pass_open = false;
    bound_pipeline = -1;
    memset( &pass, 0, sizeof(pass) );
    return true;
}

/* The frame goes to the GPU. Without done, it returns once all of it is
 * drawn. With done, it does not wait where it can: *done gets a sync file
 * that signals when the frame is drawn, and -1 if it is drawn already. */
static bool finish_frame( int *done )
{
    VkCommandBuffer cmds[2] = { setup_cmd, draw_cmd };
    VkSubmitInfo submit =
    {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 2,
        .pCommandBuffers = cmds,
    };
    VkResult res;

    if (done) *done = -1;
    end_pass();
    vkEndCommandBuffer( setup_cmd );
    vkEndCommandBuffer( draw_cmd );
    in_frame = false;
    frame_pending = true;

    if ((res = vkQueueSubmit( queue, 1, &submit, fence )) == VK_SUCCESS && done && get_fence_fd)
    {
        VkFenceGetFdInfoKHR info =
        {
            .sType = VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR,
            .fence = fence,
            .handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT,
        };
        int fd = -1;

        /* the export takes the fence's payload with it: the sync file stands for the frame now */
        if (get_fence_fd( device, &info, &fd ) == VK_SUCCESS)
        {
            if (fd < 0)
            {
                frame_drawn();
                return true;
            }
            frame_done_fd = fd;
            if ((*done = fcntl( fd, F_DUPFD_CLOEXEC, 0 )) < 0) return wait_frame();
            return true;
        }
    }
    if (res == VK_SUCCESS) res = vkWaitForFences( device, 1, &fence, VK_TRUE, WAIT_NS );
    if (res != VK_SUCCESS)
    {
        ERR( "the GPU did not draw a frame: %d\n", res );
        vkDeviceWaitIdle( device );
    }
    vkResetFences( device, 1, &fence );
    frame_drawn();
    if (res != VK_SUCCESS && compositing) give_up( "the GPU does not draw" );
    return res == VK_SUCCESS;
}

/* drawing begins, or goes on, in the image the frame is drawn into now */
static bool begin_pass( const VkClearValue *color )
{
    struct texture *t = pass.target;
    VkViewport viewport = { 0, 0, pass.width, pass.height, 0, 1 };
    VkRect2D area = { { 0, 0 }, { pass.width, pass.height } };
    VkRenderPassBeginInfo begin =
    {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = color ? clear_pass : render_pass,
        .renderArea = area,
        .clearValueCount = color ? 1 : 0,
        .pClearValues = color,
    };

    if (!t) return false;
    if (!t->framebuffer)
    {
        VkFramebufferCreateInfo info =
        {
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = render_pass,
            .attachmentCount = 1,
            .pAttachments = &t->level0,
            .width = t->width,
            .height = t->height,
            .layers = 1,
        };

        if (vkCreateFramebuffer( device, &info, NULL, &t->framebuffer ) != VK_SUCCESS)
        {
            t->framebuffer = VK_NULL_HANDLE;
            return false;
        }
    }
    set_image_layout( draw_cmd, t, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL );
    begin.framebuffer = t->framebuffer;
    vkCmdBeginRenderPass( draw_cmd, &begin, VK_SUBPASS_CONTENTS_INLINE );
    vkCmdSetViewport( draw_cmd, 0, 1, &viewport );
    vkCmdSetScissor( draw_cmd, 0, 1, &area );
    pass_open = true;
    bound_pipeline = -1;
    return true;
}

static bool open_pass(void)
{
    return pass_open || begin_pass( NULL );
}

/* screen coordinates from left,top on to clip space; the top row comes first everywhere */
static void set_target( struct texture *t, float left, float top, float width, float height )
{
    end_pass();
    pass.target = t;
    pass.width = t->width;
    pass.height = t->height;
    pass.proj[0] = 2 / width;
    pass.proj[1] = 2 / height;
    pass.proj[2] = -1 - 2 * left / width;
    pass.proj[3] = -1 - 2 * top / height;
}

/* the first thing drawn into a target */
static void clear( float r, float g, float b, float a )
{
    VkClearValue value = { .color = { .float32 = { r, g, b, a } } };

    end_pass();
    begin_pass( &value );
}

static void push_init( struct push *pc, const struct clip *clip, float opacity )
{
    memset( pc, 0, sizeof(*pc) );
    memcpy( pc->proj, pass.proj, sizeof(pc->proj) );
    pc->uv[2] = pc->uv[3] = 1;
    pc->opacity = opacity;
    pc->radius = -1;
    if (!clip) return;
    pc->clip[0] = clip->rect.left;
    pc->clip[1] = clip->rect.top;
    pc->clip[2] = clip->rect.right;
    pc->clip[3] = clip->rect.bottom;
    pc->radius = clip->radius;
}

static void push_rect( struct push *pc, float x0, float y0, float x1, float y1 )
{
    pc->rect[0] = x0;
    pc->rect[1] = y0;
    pc->rect[2] = x1;
    pc->rect[3] = y1;
}

static void push_uv( struct push *pc, float u0, float v0, float u1, float v1 )
{
    pc->uv[0] = u0;
    pc->uv[1] = v0;
    pc->uv[2] = u1;
    pc->uv[3] = v1;
}

static void push_color( struct push *pc, float r, float g, float b, float a )
{
    pc->color[0] = r;
    pc->color[1] = g;
    pc->color[2] = b;
    pc->color[3] = a;
}

/* one rectangle; t is what its shader samples, NULL if nothing */
static void draw( int pipeline, struct texture *t, int sampler, const struct push *pc )
{
    VkDescriptorSet set = VK_NULL_HANDLE;

    if (t && !(set = texture_set( t, sampler ))) return;
    if (!open_pass()) return;
    if (bound_pipeline != pipeline)
    {
        vkCmdBindPipeline( draw_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[pipeline] );
        bound_pipeline = pipeline;
    }
    if (set) vkCmdBindDescriptorSets( draw_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &set, 0, NULL );
    if (pipeline == PIPE_ACRYLIC)  /* its second texture: the grain, tiled */
    {
        VkDescriptorSet noise = noise_texture ? texture_set( noise_texture, SAMPLER_REPEAT ) : VK_NULL_HANDLE;
        if (!noise) noise = set;  /* never unbound; the shader reads it only for acrylic */
        if (noise) vkCmdBindDescriptorSets( draw_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 1, 1, &noise, 0, NULL );
    }
    vkCmdPushConstants( draw_cmd, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        0, sizeof(*pc), pc );
    vkCmdDraw( draw_cmd, 4, 1, 0, 0 );
}

/* the image as the CPU reads it, top row first, once the frame has ended and until the next begins */
static const uint8_t *read_texture( struct texture *t )
{
    VkBufferImageCopy region =
    {
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { t->width, t->height, 1 },
    };
    struct staging *s;

    if (!(s = staging_alloc( (VkDeviceSize)t->width * t->height * 4, &region.bufferOffset ))) return NULL;
    end_pass();
    set_image_layout( draw_cmd, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL );
    vkCmdCopyImageToBuffer( draw_cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->buffer, 1, &region );
    return s->map + region.bufferOffset;
}

/* width x height pixels, packed, into the image before anything of the frame is drawn */
static bool upload( struct texture *t, const uint32_t *pixels )
{
    VkBufferImageCopy region =
    {
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageExtent = { t->width, t->height, 1 },
    };
    size_t size = (size_t)t->width * t->height * 4;
    struct staging *s;

    if (!(s = staging_alloc( size, &region.bufferOffset ))) return false;
    memcpy( s->map + region.bufferOffset, pixels, size );
    set_image_layout( setup_cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL );
    vkCmdCopyBufferToImage( setup_cmd, s->buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region );
    set_image_layout( setup_cmd, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
    return true;
}

/* a rectangle of an image of pixels, stride wide: only what changed goes to the GPU */
static bool upload_rect( struct texture *t, const uint32_t *pixels, int stride, const int rect[4] )
{
    int x0 = max( rect[0], 0 ), y0 = max( rect[1], 0 );
    int x1 = min( rect[2], (int)t->width ), y1 = min( rect[3], (int)t->height );
    VkBufferImageCopy region =
    {
        .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
        .imageOffset = { x0, y0, 0 },
        .imageExtent = { x1 - x0, y1 - y0, 1 },
    };
    struct staging *s;
    uint8_t *dst;

    if (x1 <= x0 || y1 <= y0) return true;
    if (!(s = staging_alloc( (VkDeviceSize)(x1 - x0) * (y1 - y0) * 4, &region.bufferOffset ))) return false;
    dst = s->map + region.bufferOffset;
    for (int y = y0; y < y1; y++, dst += (size_t)(x1 - x0) * 4)
        memcpy( dst, pixels + (size_t)y * stride + x0, (size_t)(x1 - x0) * 4 );
    set_image_layout( setup_cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL );
    vkCmdCopyBufferToImage( setup_cmd, s->buffer, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region );
    set_image_layout( setup_cmd, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
    return true;
}

/* images are shrunk into thumbnails: smoothly, from levels each half the one before */
static void generate_mips( struct texture *t )
{
    int width = t->width, height = t->height;

    if (t->levels < 2) return;
    end_pass();
    set_image_layout( draw_cmd, t, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL );
    for (uint32_t i = 1; i < t->levels; i++)
    {
        VkImageBlit blit =
        {
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1 },
            .srcOffsets = { { 0, 0, 0 }, { width, height, 1 } },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1 },
        };

        width = max( 1, width / 2 );
        height = max( 1, height / 2 );
        blit.dstOffsets[1].x = width;
        blit.dstOffsets[1].y = height;
        blit.dstOffsets[1].z = 1;
        barrier( draw_cmd, t, i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED );
        vkCmdBlitImage( draw_cmd, t->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->image,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR );
    }
    barrier( draw_cmd, t, t->levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
             VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED );
    t->layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    t->mips_valid = true;
}

/**********************************************************************
 *          The device
 */

static VkPipeline create_pipeline( VkShaderModule vertex, const uint32_t *code, size_t size, bool blend )
{
    VkShaderModuleCreateInfo module_info =
    {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = size,
        .pCode = code,
    };
    VkPipelineShaderStageCreateInfo stages[2] =
    {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
          .module = vertex, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
          .pName = "main" },
    };
    VkPipelineVertexInputStateCreateInfo input = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo assembly =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
    };
    VkPipelineViewportStateCreateInfo viewport =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    VkPipelineRasterizationStateCreateInfo raster =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1,
    };
    VkPipelineMultisampleStateCreateInfo multisample =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    /* everything is premultiplied */
    VkPipelineColorBlendAttachmentState attachment =
    {
        .blendEnable = blend,
        .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                          VK_COLOR_COMPONENT_A_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blending =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &attachment,
    };
    VkDynamicState dynamic_states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamic =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = ARRAY_SIZE(dynamic_states),
        .pDynamicStates = dynamic_states,
    };
    VkGraphicsPipelineCreateInfo info =
    {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &input,
        .pInputAssemblyState = &assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &raster,
        .pMultisampleState = &multisample,
        .pColorBlendState = &blending,
        .pDynamicState = &dynamic,
        .layout = pipeline_layout,
        .renderPass = render_pass,
    };
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkShaderModule fragment;

    if (vkCreateShaderModule( device, &module_info, NULL, &fragment ) != VK_SUCCESS) return VK_NULL_HANDLE;
    stages[1].module = fragment;
    if (vkCreateGraphicsPipelines( device, VK_NULL_HANDLE, 1, &info, NULL, &pipeline ) != VK_SUCCESS)
        pipeline = VK_NULL_HANDLE;
    vkDestroyShaderModule( device, fragment, NULL );
    return pipeline;
}

/* what every frame is drawn with */
static bool init_drawing(void)
{
    static const struct { const uint32_t *code; size_t size; bool blend; } shaders[PIPE_COUNT] =
    {
        [PIPE_TEXTURE] = { shader_texture_frag, sizeof(shader_texture_frag), true },
        [PIPE_COLOR]   = { shader_color_frag, sizeof(shader_color_frag), true },
        [PIPE_ACRYLIC] = { shader_acrylic_frag, sizeof(shader_acrylic_frag), true },
        [PIPE_SHADOW]  = { shader_shadow_frag, sizeof(shader_shadow_frag), true },
        [PIPE_OUTLINE] = { shader_outline_frag, sizeof(shader_outline_frag), true },
        [PIPE_DOWN]    = { shader_down_frag, sizeof(shader_down_frag), false },
        [PIPE_UP]      = { shader_up_frag, sizeof(shader_up_frag), false },
    };
    /* what is in the image stays: a frame is drawn in several goes, around its backdrops */
    VkAttachmentDescription attachment =
    {
        .format = FORMAT,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    };
    VkAttachmentReference reference = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpass =
    {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &reference,
    };
    VkRenderPassCreateInfo pass_info =
    {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &attachment,
        .subpassCount = 1,
        .pSubpasses = &subpass,
    };
    VkDescriptorSetLayoutBinding binding =
    {
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    VkDescriptorSetLayoutCreateInfo set_info =
    {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1,
        .pBindings = &binding,
    };
    VkPushConstantRange range = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(struct push) };
    VkDescriptorSetLayout set_layouts[2];  /* the texture drawn; the acrylic's grain */
    VkPipelineLayoutCreateInfo layout_info =
    {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 2,
        .pSetLayouts = set_layouts,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range,
    };
    VkSamplerCreateInfo sampler_info =
    {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    };
    VkShaderModuleCreateInfo vertex_info =
    {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(shader_quad_vert),
        .pCode = shader_quad_vert,
    };
    VkShaderModule vertex;
    bool ok = true;

    if (vkCreateRenderPass( device, &pass_info, NULL, &render_pass ) != VK_SUCCESS) return false;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;  /* nothing is read back into the tiles */
    if (vkCreateRenderPass( device, &pass_info, NULL, &clear_pass ) != VK_SUCCESS) return false;
    if (vkCreateDescriptorSetLayout( device, &set_info, NULL, &set_layout ) != VK_SUCCESS) return false;
    set_layouts[0] = set_layouts[1] = set_layout;
    if (vkCreatePipelineLayout( device, &layout_info, NULL, &pipeline_layout ) != VK_SUCCESS) return false;

    sampler_info.magFilter = sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    if (vkCreateSampler( device, &sampler_info, NULL, &samplers[SAMPLER_LINEAR] ) != VK_SUCCESS) return false;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.maxLod = VK_LOD_CLAMP_NONE;
    if (vkCreateSampler( device, &sampler_info, NULL, &samplers[SAMPLER_MIP] ) != VK_SUCCESS) return false;
    sampler_info.magFilter = sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.maxLod = 0;
    if (vkCreateSampler( device, &sampler_info, NULL, &samplers[SAMPLER_NEAREST] ) != VK_SUCCESS) return false;
    sampler_info.addressModeU = sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;  /* the grain, tiled */
    if (vkCreateSampler( device, &sampler_info, NULL, &samplers[SAMPLER_REPEAT] ) != VK_SUCCESS) return false;

    if (vkCreateShaderModule( device, &vertex_info, NULL, &vertex ) != VK_SUCCESS) return false;
    for (int i = 0; i < PIPE_COUNT && ok; i++)
        ok = (pipelines[i] = create_pipeline( vertex, shaders[i].code, shaders[i].size, shaders[i].blend )) != VK_NULL_HANDLE;
    vkDestroyShaderModule( device, vertex, NULL );
    return ok;
}

static bool has_extension( const VkExtensionProperties *list, uint32_t count, const char *name )
{
    for (uint32_t i = 0; i < count; i++) if (!strcmp( list[i].extensionName, name )) return true;
    return false;
}

static bool init_device( VkPhysicalDeviceProperties *props )
{
    static const char *const needed[] =
    {
        VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
    };
    VkApplicationInfo app =
    {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "dwm",
        .apiVersion = VK_API_VERSION_1_1,
    };
    VkInstanceCreateInfo instance_info = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
    VkQueueFamilyProperties families[16];
    uint32_t family_count = ARRAY_SIZE(families), extension_count = 0, enabled_count = 0, count = 1;
    VkExtensionProperties *extensions;
    const char *enabled[4];
    float priority = 1;
    VkDeviceQueueCreateInfo queue_info =
    {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    VkDeviceCreateInfo device_info =
    {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_info,
        .ppEnabledExtensionNames = enabled,
    };
    VkCommandPoolCreateInfo pool_info =
    {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
    };
    VkCommandBufferAllocateInfo buffers_info =
    {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 2,
    };
    VkExportFenceCreateInfo fence_export =
    {
        .sType = VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT,
    };
    VkFenceCreateInfo fence_info = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkPhysicalDeviceExternalFenceInfo fence_query =
    {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_FENCE_INFO,
        .handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT,
    };
    VkExternalFenceProperties fence_props = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_FENCE_PROPERTIES };
    VkCommandBuffer buffers[2];
    bool fence_fd = false;
    VkResult res;

    if ((res = vkCreateInstance( &instance_info, NULL, &instance )) != VK_SUCCESS)
    {
        ERR( "no Vulkan: %d\n", res );
        return false;
    }
    if (vkEnumeratePhysicalDevices( instance, &count, &physical ) < 0 || !count)
    {
        ERR( "no Vulkan device\n" );
        return false;
    }
    vkGetPhysicalDeviceProperties( physical, props );
    max_size = props->limits.maxImageDimension2D;
    vkGetPhysicalDeviceMemoryProperties( physical, &memory_props );
    vkGetPhysicalDeviceQueueFamilyProperties( physical, &family_count, families );
    for (queue_family = 0; queue_family < family_count; queue_family++)
        if (families[queue_family].queueFlags & VK_QUEUE_GRAPHICS_BIT) break;
    if (queue_family == family_count || props->apiVersion < VK_API_VERSION_1_1)
    {
        ERR( "%s: not enough of Vulkan\n", props->deviceName );
        return false;
    }

    vkEnumerateDeviceExtensionProperties( physical, NULL, &extension_count, NULL );
    if (!(extensions = calloc( extension_count + 1, sizeof(*extensions) ))) return false;
    vkEnumerateDeviceExtensionProperties( physical, NULL, &extension_count, extensions );
    for (int i = 0; i < ARRAY_SIZE(needed); i++)
    {
        if (!has_extension( extensions, extension_count, needed[i] ))
        {
            ERR( "%s has no %s\n", props->deviceName, needed[i] );
            free( extensions );
            return false;
        }
        enabled[enabled_count++] = needed[i];
    }
    /* a frame's end as a sync file for the screen: dwm itself does not wait */
    vkGetPhysicalDeviceExternalFenceProperties( physical, &fence_query, &fence_props );
    if (has_extension( extensions, extension_count, VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME ) &&
        (fence_props.externalFenceFeatures & VK_EXTERNAL_FENCE_FEATURE_EXPORTABLE_BIT))
    {
        enabled[enabled_count++] = VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME;
        fence_info.pNext = &fence_export;
        fence_fd = true;
    }
    free( extensions );

    queue_info.queueFamilyIndex = queue_family;
    device_info.enabledExtensionCount = enabled_count;
    if ((res = vkCreateDevice( physical, &device_info, NULL, &device )) != VK_SUCCESS)
    {
        ERR( "no device on %s: %d\n", props->deviceName, res );
        return false;
    }
    vkGetDeviceQueue( device, queue_family, 0, &queue );
    if (!(get_buffer_properties = (void *)vkGetDeviceProcAddr( device, "vkGetAndroidHardwareBufferPropertiesANDROID" )))
        return false;
    if (fence_fd) get_fence_fd = (void *)vkGetDeviceProcAddr( device, "vkGetFenceFdKHR" );

    pool_info.queueFamilyIndex = queue_family;
    if (vkCreateCommandPool( device, &pool_info, NULL, &command_pool ) != VK_SUCCESS) return false;
    buffers_info.commandPool = command_pool;
    if (vkAllocateCommandBuffers( device, &buffers_info, buffers ) != VK_SUCCESS) return false;
    setup_cmd = buffers[0];
    draw_cmd = buffers[1];
    if (vkCreateFence( device, &fence_info, NULL, &fence ) != VK_SUCCESS) return false;
    if (!init_drawing())
    {
        ERR( "%s does not take the shaders\n", props->deviceName );
        return false;
    }
    return true;
}

bool gpu_start(void)
{
    const char *cpu = getenv( "ARCTIC_DWM_CPU" );
    VkPhysicalDeviceProperties props;

    if ((cpu && *cpu == '1') || !trial_begin() || !init_device( &props ))
    {
        MESSAGE( "dwm: composing on the CPU\n" );
        return false;
    }
    compositing = true;
    MESSAGE( "dwm: composing on the GPU: %s (Vulkan %u.%u.%u)%s\n", props.deviceName,
             VK_API_VERSION_MAJOR( props.apiVersion ), VK_API_VERSION_MINOR( props.apiVersion ),
             VK_API_VERSION_PATCH( props.apiVersion ), get_fence_fd ? "" : ", frames waited for" );
    return true;
}

bool gpu_active(void)
{
    return compositing;
}

/* an AHardwareBuffer as an image, without a copy */
static struct texture *import_buffer( AHardwareBuffer *buffer, int width, int height, VkImageUsageFlags usage, bool bgra, VkResult *error )
{
    VkAndroidHardwareBufferPropertiesANDROID buffer_props = { .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID };
    VkExternalMemoryImageCreateInfo external =
    {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID,
    };
    VkImageCreateInfo info =
    {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &external,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = FORMAT,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImportAndroidHardwareBufferInfoANDROID import =
    {
        .sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,
        .buffer = buffer,
    };
    VkMemoryDedicatedAllocateInfo dedicated =
    {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .pNext = &import,
    };
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &dedicated };
    struct texture *t;
    VkResult res = VK_ERROR_OUT_OF_HOST_MEMORY;

    if (!(t = calloc( 1, sizeof(*t) ))) goto done;
    t->width = width;
    t->height = height;
    t->levels = 1;
    t->bgra = bgra;
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if ((res = get_buffer_properties( device, buffer, &buffer_props )) != VK_SUCCESS) goto failed;
    if ((res = vkCreateImage( device, &info, NULL, &t->image )) != VK_SUCCESS) goto failed;
    dedicated.image = t->image;
    alloc.allocationSize = buffer_props.allocationSize;
    alloc.memoryTypeIndex = memory_type( buffer_props.memoryTypeBits, 0 );
    if (alloc.memoryTypeIndex == UINT32_MAX) goto failed;
    if ((res = vkAllocateMemory( device, &alloc, NULL, &t->memory )) != VK_SUCCESS) goto failed;
    if ((res = vkBindImageMemory( device, t->image, t->memory, 0 )) != VK_SUCCESS) goto failed;
    if (!texture_views( t )) goto failed;
    texture_link( t );
    return t;

failed:
    texture_destroy( t );
done:
    *error = res;
    return NULL;
}

bool gpu_set_screen( int index, AHardwareBuffer *buffer, int width, int height )
{
    VkResult res;
    struct texture *t = import_buffer( buffer, width, height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, false, &res );

    if (!t)
    {
        ERR( "the GPU does not take a %dx%d buffer of the screen: %d\n", width, height, res );
        give_up( "no image of the screen" );
        return false;
    }
    texture_free( screens[index] );
    screens[index] = t;
    return true;
}

/* a program's buffer: only read here */
void *gpu_import( AHardwareBuffer *buffer, bool bgra )
{
    AHardwareBuffer_Desc desc;
    struct texture *t;
    VkResult res;

    if (!compositing) return NULL;
    AHardwareBuffer_describe( buffer, &desc );
    if (desc.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM && desc.format != AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM)
    {
        ERR( "a buffer of format %#x is not shown\n", desc.format );
        return NULL;
    }
    if (!(t = import_buffer( buffer, desc.width, desc.height, VK_IMAGE_USAGE_SAMPLED_BIT, bgra, &res )))
        ERR( "the GPU does not take a program's %ux%u buffer: %d\n", desc.width, desc.height, res );
    return t;
}

void gpu_import_free( void *texture )
{
    texture_free( texture );
}

static struct { int client; uint32_t number; } releases[64];
static uint32_t release_count;

static void send_releases(void)
{
    for (uint32_t i = 0; i < release_count; i++) external_released( releases[i].client, releases[i].number );
    release_count = 0;
}

void gpu_release( int client, uint32_t number )
{
    if ((!in_frame && !frame_pending) || release_count == ARRAY_SIZE(releases))
    {
        external_released( client, number );
        return;
    }
    releases[release_count].client = client;
    releases[release_count++].number = number;
}

void gpu_forget_client( int client )
{
    for (uint32_t i = 0; i < release_count;)
    {
        if (releases[i].client == client) releases[i] = releases[--release_count];
        else i++;
    }
}

/**********************************************************************
 *          Textures
 */

/* the pixels of a surface drawn by GDI, uploaded when they changed */
static struct texture *shm_texture( struct surface *s )
{
    struct texture *t;

    if (!s->pixels) return NULL;
    t = s->texture;
    if (t && (t->width != s->width || t->height != s->height))
    {
        texture_free( t );
        t = s->texture = NULL;
    }
    if (!t)
    {
        if (!(t = s->texture = texture_create( s->width, s->height, false, true ))) return NULL;
        s->texture_stale = true;
        s->stale_rect[0] = s->stale_rect[1] = 0;
        s->stale_rect[2] = s->width;
        s->stale_rect[3] = s->height;
    }
    if (s->texture_stale)
    {
        bool whole = !s->stale_rect[0] && !s->stale_rect[1] && s->stale_rect[2] >= s->width &&
                     s->stale_rect[3] >= s->height;
        bool ok = whole || s->stale_rect[2] <= s->stale_rect[0] ? upload( t, s->pixels )
                                                                 : upload_rect( t, s->pixels, s->width, s->stale_rect );

        if (!ok) return t->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? t : NULL;
        s->texture_stale = false;
        memset( s->stale_rect, 0, sizeof(s->stale_rect) );
    }
    return t;
}

void gpu_surface_gone( struct surface *s )
{
    texture_free( s->texture );
    s->texture = NULL;
}

/* an image the size of a window, to draw it into */
static struct texture *image_alloc( struct window_image *image, int width, int height )
{
    struct texture *t;

    t = image->texture;
    if (t && (image->width != width || image->height != height))
    {
        texture_free( t );
        t = image->texture = NULL;
        image->width = image->height = 0;
    }
    if (!t && !(t = image->texture = texture_create( width, height, true, false ))) return NULL;
    image->width = width;
    image->height = height;
    return t;
}

void gpu_image_free( struct window_image *image )
{
    texture_free( image->texture );
    image->texture = NULL;
    image->width = image->height = 0;
}

/**********************************************************************
 *          Drawing
 */

/* ... and over it what the GPU drew in parts of the window */
static void draw_externals( const struct dwm_window *w, bool gpu_only, const struct xform *xform, const struct clip *clip, float opacity )
{
    const int width = w->right - w->left, height = w->bottom - w->top;

    for (struct external *e = externals; e; e = e->next)
    {
        int left = max( e->rect.left, 0 ), top = max( e->rect.top, 0 );
        int right = min( e->rect.right, width ), bottom = min( e->rect.bottom, height );
        float w_ = e->rect.right - e->rect.left, h_ = e->rect.bottom - e->rect.top;
        struct texture *t;
        struct push pc;

        if (e->hwnd != w->hwnd || e->current == -1 || right <= left || bottom <= top) continue;
        t = e->textures[e->current];
        if (e->fresh)
        {
            /* the program's device gave it, whatever it was here before */
            barrier( setup_cmd, t, 0, 1, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_QUEUE_FAMILY_EXTERNAL, queue_family );
            t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            e->fresh = false;
        }
        push_init( &pc, clip, opacity );
        pc.mode = gpu_only ? LAYER_PREMULTIPLIED : LAYER_OPAQUE;  /* a menu has its shadow in it */
        push_rect( &pc, (w->left + left) * xform->sx + xform->tx, (w->top + top) * xform->sy + xform->ty,
                   (w->left + right) * xform->sx + xform->tx, (w->top + bottom) * xform->sy + xform->ty );
        push_uv( &pc, (left - e->rect.left) / w_, (top - e->rect.top) / h_, (right - e->rect.left) / w_, (bottom - e->rect.top) / h_ );
        draw( PIPE_TEXTURE, t, SAMPLER_LINEAR, &pc );
    }
}

/* what the window draws, where xform puts it */
static void draw_surface( const struct window_draw *draw_, const struct xform *xform, const struct clip *clip, float opacity )
{
    const struct dwm_window *w = draw_->w;
    struct surface *s = find_surface( w->hwnd );
    enum layer_mode mode;
    int width, height;
    struct texture *t;
    struct push pc;

    if (!s || !(t = shm_texture( s ))) return;
    width = min( s->width, w->right - w->left );
    height = min( s->height, w->bottom - w->top );
    if (width <= 0 || height <= 0) return;
    mode = draw_->mode( s, draw_ );
    if (w->ex_style & WS_EX_LAYERED) opacity *= s->opacity / 255.0f;
    push_init( &pc, clip, opacity );
    pc.mode = mode;
    /* a title bar alone over a backdrop: keyed above this row only */
    if (draw_->caption && (mode == LAYER_KEYED || mode == LAYER_KEYED_LIGHT))
    {
        pc.key[0] = 1;
        pc.key[1] = (w->top + (float)draw_->caption) * xform->sy + xform->ty;
    }
    push_rect( &pc, w->left * xform->sx + xform->tx, w->top * xform->sy + xform->ty,
               (w->left + width) * xform->sx + xform->tx, (w->top + height) * xform->sy + xform->ty );
    push_uv( &pc, 0, 0, (float)width / s->width, (float)height / s->height );
    draw( PIPE_TEXTURE, t, SAMPLER_LINEAR, &pc );
    if (externals) draw_externals( w, s->gpu_only, xform, clip, opacity );
}

static void draw_image( const struct window_image *image, const struct frect *dest, const RECT *source,
                        const struct clip *clip, float opacity )
{
    struct texture *t = image->texture;
    struct push pc;

    if (!t || t->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    push_init( &pc, clip, opacity );
    pc.mode = LAYER_PREMULTIPLIED;
    push_rect( &pc, dest->left, dest->top, dest->right, dest->bottom );
    if (source)
        push_uv( &pc, (float)source->left / image->width, (float)source->top / image->height,
                 (float)source->right / image->width, (float)source->bottom / image->height );
    draw( PIPE_TEXTURE, t, t->mips_valid ? SAMPLER_MIP : SAMPLER_LINEAR, &pc );
}

/* the window as it is now, into an image of its size */
static bool render_window_image( const struct window_draw *draw_, struct window_image *image, bool mipmaps )
{
    const struct dwm_window *w = draw_->w;
    const struct xform identity = { 1, 1, 0, 0 };
    int width = w->right - w->left, height = w->bottom - w->top;
    __typeof__(pass) saved = pass;
    struct texture *t;

    end_pass();
    if (!(t = image_alloc( image, width, height ))) return false;
    set_target( t, w->left, w->top, width, height );
    clear( 0, 0, 0, 0 );
    draw_surface( draw_, &identity, NULL, 1 );
    end_pass();
    t->mips_valid = false;
    /* it may be shrunk into a thumbnail */
    if (mipmaps) generate_mips( t );
    set_image_layout( draw_cmd, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
    pass = saved;
    return true;
}

bool gpu_snapshot( struct window_state *ws, const struct dwm_window *w )
{
    struct window_draw draw_;
    bool ok;

    if (!compositing || !begin_frame()) return false;
    scene_static_draw( &draw_, w, ws );
    ok = render_window_image( &draw_, &ws->snapshot, true );
    if (!finish_frame( NULL ) || !ok) return false;
    ws->snapshot_rect.left = w->left;
    ws->snapshot_rect.top = w->top;
    ws->snapshot_rect.right = w->right;
    ws->snapshot_rect.bottom = w->bottom;
    ws->snapshot_valid = true;
    return true;
}

/* the levels for a backdrop of that size: the ones it had, or those of the size not seen the longest */
static struct blur_chain *blur_chain( int width, int height )
{
    struct blur_chain *chain = &blur_chains[0];

    for (int i = 0; i < BLUR_CHAINS; i++)
    {
        if (blur_chains[i].level[1] && blur_chains[i].width == width && blur_chains[i].height == height)
        {
            blur_chains[i].used = ++blur_clock;
            return &blur_chains[i];
        }
        if (blur_chains[i].used < chain->used) chain = &blur_chains[i];
    }
    for (int level = 1; level <= BLUR_LEVELS; level++)
    {
        texture_free( chain->level[level] );
        chain->level[level] = texture_create( max( 1, width >> level ), max( 1, height >> level ), false, false );
    }
    for (int level = 1; level <= BLUR_LEVELS; level++)
    {
        if (chain->level[level]) continue;
        for (level = 1; level <= BLUR_LEVELS; level++)
        {
            texture_free( chain->level[level] );
            chain->level[level] = NULL;
        }
        chain->used = 0;
        return NULL;
    }
    chain->width = width;
    chain->height = height;
    chain->used = ++blur_clock;
    return chain;
}

/* one pass of the blur: the part uv of one image, over the whole of another */
static void blur_pass( int pipeline, struct texture *from, const float *uv, struct texture *to, float offset )
{
    struct push pc;

    set_target( to, 0, 0, to->width, to->height );
    clear( 0, 0, 0, 0 );
    push_init( &pc, NULL, 1 );
    push_rect( &pc, 0, 0, to->width, to->height );
    if (uv) push_uv( &pc, uv[0], uv[1], uv[2], uv[3] );
    pc.half_px[0] = 0.5f / from->width;
    pc.half_px[1] = 0.5f / from->height;
    pc.mode = offset;
    draw( pipeline, from, SAMPLER_LINEAR, &pc );
    end_pass();
    set_image_layout( draw_cmd, to, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
}

/* DWMWA_ARCTIC_BLUR, 1-100, as halvings and how far each one samples: 50
 * is the default, 3 halvings 2 apart; 0 is the default too */
static void blur_strength( UINT32 strength, int *levels, float *offset )
{
    *levels = BLUR_DEFAULT;
    *offset = BLUR_OFFSET;
    if (!strength) return;
    if (strength <= 10) { *levels = 1; *offset = 1.0f + 2.0f * (strength - 1) / 9; }
    else if (strength <= 33) { *levels = 2; *offset = 1.0f + 2.0f * (strength - 11) / 22; }
    else if (strength <= 66) { *levels = 3; *offset = 1.0f + 2.0f * (strength - 34) / 32; }
    else { *levels = 4; *offset = 1.0f + 2.0f * (min( strength, 100 ) - 67) / 33; }
}

/* The colours of the acrylic of Windows 11 from a tint and its opacity, as
 * WinUI's AcrylicBrush works them out when it is given no luminosity opacity
 * (GetTintOpacityModifier, GetLuminosityColor in AcrylicBrush.cpp,
 * microsoft-ui-xaml): the tint's opacity is held down towards white and
 * black unless it is saturated, and the luminosity colour is the tint with
 * its HSV value kept between 0.125 and 0.965, its opacity the tint's mapped
 * onto 0.15-1.03. */
static void acrylic_colors( const float tint[4], float eff[4], float lum[4] )
{
    float r = tint[0], g = tint[1], b = tint[2], a = tint[3];
    float v = max( r, max( g, b ) ), s = v > 0 ? (v - min( r, min( g, b ) )) / v : 0;
    float modifier = 0.90f, cv;

    if (v != 0.5f)
    {
        float suppression = 0.90f - (v > 0.5f ? 0.45f : 0.85f);
        if (s > 0) suppression *= max( 1 - s * 2, 0.0f );
        modifier = 0.90f - suppression * fabsf( v - 0.5f ) / 0.5f;
    }
    eff[0] = r; eff[1] = g; eff[2] = b; eff[3] = a * modifier;

    cv = min( max( v, 0.125f ), 0.965f );
    if (v > 0) { lum[0] = r * cv / v; lum[1] = g * cv / v; lum[2] = b * cv / v; }
    else lum[0] = lum[1] = lum[2] = cv;
    lum[3] = min( a * (1.03f - 0.15f) + 0.15f, 1.0f );
}

/* WinUI's noise texture, grey, opaque, once per device */
static void ensure_noise(void)
{
    uint32_t *pixels;

    if (noise_texture || !(noise_texture = texture_create( 256, 256, false, true ))) return;
    if ((pixels = malloc( sizeof(acrylic_noise) * 4 )))
    {
        for (size_t i = 0; i < sizeof(acrylic_noise); i++)
            pixels[i] = 0xff000000u | acrylic_noise[i] * 0x010101u;
        if (upload( noise_texture, pixels ))
        {
            free( pixels );
            return;
        }
        free( pixels );
    }
    texture_free( noise_texture );
    noise_texture = NULL;
}

/* what lies behind the window on this monitor, blurred and tinted: acrylic;
 * behind its title bar alone when it asks for that */
static void draw_backdrop( const struct window_draw *draw_, int ox, int oy )
{
    struct frect shown = draw_->shown, *r = &shown;
    float tint[4] =
    {
        ((draw_->tint >> 16) & 0xff) / 255.0f, ((draw_->tint >> 8) & 0xff) / 255.0f, (draw_->tint & 0xff) / 255.0f,
        (draw_->tint >> 24) / 255.0f
    };
    int x0, y0, x1, y1, width, height, levels;
    struct texture *target = pass.target;
    struct blur_chain *chain;
    struct push pc;
    float uv[4], offset;

    if (draw_->caption && draw_->w && draw_->w->bottom > draw_->w->top)
        r->bottom = min( r->bottom, r->top + draw_->caption * (shown.bottom - shown.top) /
                                             (float)(draw_->w->bottom - draw_->w->top) );
    blur_strength( draw_->strength, &levels, &offset );
    if (!draw_->blur)
    {
        push_init( &pc, &draw_->clip, draw_->opacity * (1 - draw_->backdrop_fade) );
        push_color( &pc, tint[0] * tint[3], tint[1] * tint[3], tint[2] * tint[3], tint[3] );
        push_rect( &pc, r->left, r->top, r->right, r->bottom );
        draw( PIPE_COLOR, NULL, 0, &pc );
        return;
    }

    /* the part of this monitor's frame behind it, with a margin: output coordinates */
    x0 = max( 0, (int)floorf( r->left ) - ox - BLUR_MARGIN );
    y0 = max( 0, (int)floorf( r->top ) - oy - BLUR_MARGIN );
    x1 = min( pass.width, (int)ceilf( r->right ) - ox + BLUR_MARGIN );
    y1 = min( pass.height, (int)ceilf( r->bottom ) - oy + BLUR_MARGIN );
    if (x1 <= x0 || y1 <= y0 || !target || draw_->backdrop_fade >= 1) return;
    width = x1 - x0;
    height = y1 - y0;
    if (!(chain = blur_chain( width, height ))) return;

    {
        __typeof__(pass) saved = pass;

        /* the frame so far is what the first halving reads */
        end_pass();
        set_image_layout( draw_cmd, target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
        uv[0] = (float)x0 / target->width;
        uv[1] = (float)y0 / target->height;
        uv[2] = (float)x1 / target->width;
        uv[3] = (float)y1 / target->height;
        blur_pass( PIPE_DOWN, target, uv, chain->level[1], offset );
        for (int level = 2; level <= levels; level++)
            blur_pass( PIPE_DOWN, chain->level[level - 1], NULL, chain->level[level], offset );
        for (int level = levels - 1; level >= 1; level--)
            blur_pass( PIPE_UP, chain->level[level + 1], NULL, chain->level[level], offset );
        pass = saved;
    }

    push_init( &pc, &draw_->clip, draw_->opacity * (1 - draw_->backdrop_fade) );
    if (draw_->grain)  /* acrylic: the recipe of Windows 11 (shaders/acrylic.frag) */
    {
        float eff[4], lum[4];

        ensure_noise();
        if (draw_->luminosity > 0)  /* a material of Windows 11: its numbers as they are */
        {
            memcpy( eff, tint, sizeof(eff) );
            memcpy( lum, tint, sizeof(lum) );
            lum[3] = draw_->luminosity;
        }
        else acrylic_colors( tint, eff, lum );
        push_color( &pc, eff[0], eff[1], eff[2], eff[3] );
        pc.half_px[0] = lum[0];
        pc.half_px[1] = lum[1];
        pc.key[0] = lum[2];
        pc.key[1] = lum[3];
        pc.mode = 1;
    }
    else push_color( &pc, tint[0], tint[1], tint[2], tint[3] );
    push_rect( &pc, r->left, r->top, r->right, r->bottom );
    push_uv( &pc, (r->left - ox - x0) / width, (r->top - oy - y0) / height,
             (r->right - ox - x0) / width, (r->bottom - oy - y0) / height );
    draw( PIPE_ACRYLIC, chain->level[1], SAMPLER_LINEAR, &pc );
}

static void draw_thumbnail( const struct thumbnail_draw *t )
{
    struct window_state *ws = t->source_state;
    struct window_draw draw_;
    const struct window_image *image;
    struct clip clip;

    if (!ws) return;
    clip.rect = t->dest;
    clip.radius = t->radius;
    if (t->from_snapshot) image = &ws->snapshot;
    else
    {
        scene_static_draw( &draw_, t->source, ws );
        if (!render_window_image( &draw_, &ws->scratch, true )) return;
        image = &ws->scratch;
    }
    draw_image( image, &t->dest, &t->source_rect, t->radius > 0 ? &clip : NULL, t->opacity );
}

/* the shadows of the two visual styles: how far the wide one drops, its
 * sigma, its strength and the close one's, how far around it all reaches */
static const struct { float offset, sigma, wide, close, spread; } shadow_styles[] =
{
    { 3.0f,  7.0f, 0.20f, 0.09f, 28.0f },  /* Windows 10: narrow */
    { 8.0f, 13.0f, 0.25f, 0.11f, 52.0f },  /* Windows 11: wide and soft */
};
static void draw_shadow( const struct window_draw *draw_ )
{
    const struct frect *r = &draw_->shown;
    const float offset = shadow_styles[!!shadow_style].offset, spread = shadow_styles[!!shadow_style].spread;
    struct clip clip = draw_->clip;
    struct push pc;

    clip.radius = max( clip.radius, 0.0f );
    push_init( &pc, &clip, draw_->opacity );
    push_color( &pc, offset, shadow_styles[!!shadow_style].sigma, shadow_styles[!!shadow_style].wide,
                shadow_styles[!!shadow_style].close );
    push_rect( &pc, r->left - spread, r->top - spread, r->right + spread, r->bottom + spread + offset );
    draw( PIPE_SHADOW, NULL, 0, &pc );
}

/* the thin line around a rectangle, on its outermost pixels */
static void draw_line( const struct window_draw *draw_, float r_, float g, float b, float a )
{
    const struct frect *r = &draw_->shown;
    struct clip clip = draw_->clip;
    struct push pc;

    clip.radius = max( clip.radius, 0.0f );
    push_init( &pc, &clip, draw_->opacity );
    push_color( &pc, r_, g, b, a );
    push_rect( &pc, r->left - 1, r->top - 1, r->right + 1, r->bottom + 1 );
    draw( PIPE_OUTLINE, NULL, 0, &pc );
}

/* The taskbar of Windows 11 (TaskbarBackground in its Taskbar.View): over the
 * acrylic, a Rectangle "BackgroundStroke" 1 px high filled with
 * SurfaceStrokeColorDefault, #66757575 in both themes, on the edge that faces
 * the screen: the top of a taskbar at the bottom. A look of the user's own
 * gives its own colour (DWMWA_ARCTIC_EDGE), alpha 0 for none. */
static void draw_taskbar_stroke( const struct window_draw *draw_, int ox, int oy )
{
    const struct frect *r = &draw_->shown;
    const uint32_t c = draw_->edge ? draw_->edge : 0x66757575;  /* 0xAABBGGRR */
    const float a = (c >> 24) / 255.0f;  /* premultiplied below */
    struct frect line = *r;
    struct push pc;

    if (!a) return;
    if (r->right - r->left >= r->bottom - r->top)  /* across the screen: at its bottom or top */
    {
        if (r->top - oy > pass.height / 2) line.bottom = line.top + 1;
        else line.top = line.bottom - 1;
    }
    else if (r->left - ox > pass.width / 2) line.right = line.left + 1;  /* at the right: its left */
    else line.left = line.right - 1;
    push_init( &pc, &draw_->clip, draw_->opacity );
    push_color( &pc, (c & 0xff) / 255.0f * a, ((c >> 8) & 0xff) / 255.0f * a, ((c >> 16) & 0xff) / 255.0f * a, a );
    push_rect( &pc, line.left, line.top, line.right, line.bottom );
    draw( PIPE_COLOR, NULL, 0, &pc );
}

static void draw_window( const struct window_draw *draw_, int ox, int oy )
{
    struct window_state *ws = draw_->ws;
    struct thumbnail_draw thumbs[32];
    uint32_t count;

    if (draw_->preview)
    {
        /* where a dragged window would snap: the light acrylic with a lighter
         * edge, white at a half, premultiplied */
        draw_backdrop( draw_, ox, oy );
        draw_line( draw_, 0.5f, 0.5f, 0.5f, 0.5f );
        return;
    }
    if (draw_->decorated) draw_shadow( draw_ );
    if (draw_->backdrop) draw_backdrop( draw_, ox, oy );

    if (draw_->from_snapshot)
    {
        if (ws && ws->snapshot_valid)
            draw_image( &ws->snapshot, &draw_->shown, NULL, &draw_->clip, draw_->opacity * draw_->content_alpha );
        /* the window as it is now fades in over what it showed before */
        if (draw_->live_opacity > 0)
            draw_surface( draw_, &draw_->live_xform, &draw_->clip, draw_->opacity * draw_->live_opacity );
    }
    else draw_surface( draw_, &draw_->xform, draw_->clip.radius > 0 ? &draw_->clip : NULL,
                       draw_->opacity * draw_->content_alpha );
    /* black at a fifth: the light grey line of Windows 11 over a white frame */
    if (draw_->decorated) draw_line( draw_, 0, 0, 0, 0.2f );
    if (shadow_style == 1 && draw_->w->band && draw_->backdrop && !draw_->from_snapshot)
        draw_taskbar_stroke( draw_, ox, oy );

    count = scene_thumbnails( draw_, thumbs, ARRAY_SIZE(thumbs) );
    for (uint32_t i = 0; i < count; i++) draw_thumbnail( &thumbs[i] );
}

/* nothing shows under it: opaque over all of that part of the screen */
static bool hides_all_below( const struct window_draw *d, int ox, int oy, int width, int height )
{
    const struct surface *s;

    if (d->preview || d->backdrop || d->from_snapshot || d->opacity < 1 || d->clip.radius > 0) return false;
    if (d->w->ex_style & WS_EX_LAYERED) return false;
    if (!(s = find_surface( d->w->hwnd )) || !s->pixels || d->mode( s, d ) != LAYER_OPAQUE) return false;
    return d->shown.left <= ox && d->shown.top <= oy && d->shown.right >= ox + width && d->shown.bottom >= oy + height &&
           d->shown.left + s->width >= ox + width && d->shown.top + s->height >= oy + height;
}

/* the desktop from ox,oy on, into an image of width x height */
static void draw_scene( struct texture *target, int ox, int oy, int width, int height )
{
    static struct window_draw draws[512];
    uint32_t count, first;

    set_target( target, ox, oy, width, height );
    clear( ((background >> 16) & 0xff) / 255.0f, ((background >> 8) & 0xff) / 255.0f, (background & 0xff) / 255.0f, 1 );

    count = scene_windows( draws, ARRAY_SIZE(draws) );
    for (first = count; first > 0; first--) if (hides_all_below( &draws[first - 1], ox, oy, width, height )) break;
    for (uint32_t i = first ? first - 1 : 0; i < count; i++)
    {
        const struct window_draw *d = &draws[i];

        if (d->shown.right <= ox || d->shown.bottom <= oy || d->shown.left >= ox + width || d->shown.top >= oy + height)
            continue;
        draw_window( d, ox, oy );
    }
}

/* Android draws the pointer */
bool gpu_render( int index, int *done )
{
    struct texture *target = screens[index];

    *done = -1;
    if (!compositing || !target || !begin_frame()) return false;
    trial_frame( false );
    draw_scene( target, 0, 0, target->width, target->height );
    /* the screen reads it; the next frame draws it anew */
    end_pass();
    barrier( draw_cmd, target, 0, 1, target->layout, VK_IMAGE_LAYOUT_GENERAL, queue_family, VK_QUEUE_FAMILY_FOREIGN_EXT );
    target->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!finish_frame( done )) return false;
    trial_frame( true );
    return true;
}

/* The desktop as it is composed, as Windows has it on PrintScreen and in
 * BitBlt from the screen: BGRA, top row first, opaque. */
bool gpu_capture( int x, int y, int width, int height, uint32_t *pixels )
{
    size_t count = (size_t)width * height;
    const uint32_t *data;

    if (!compositing) return false;
    if (capture_target && (capture_target->width != width || capture_target->height != height))
    {
        texture_free( capture_target );
        capture_target = NULL;
    }
    if (!capture_target && !(capture_target = texture_create( width, height, false, false ))) return false;
    if (!begin_frame()) return false;
    draw_scene( capture_target, x, y, width, height );
    data = (const uint32_t *)read_texture( capture_target );
    if (!finish_frame( NULL ) || !data) return false;
    for (size_t i = 0; i < count; i++)
        pixels[i] = 0xff000000 | ((data[i] & 0xff) << 16) | (data[i] & 0xff00) | ((data[i] >> 16) & 0xff);
    return true;
}
