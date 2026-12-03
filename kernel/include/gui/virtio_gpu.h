/**
 * @file virtio_gpu.h
 * @brief A minimal virtio-gpu 2D driver, on the control queue
 *
 * GET_DISPLAY_INFO, RESOURCE_CREATE_2D, RESOURCE_ATTACH_BACKING,
 * SET_SCANOUT, TRANSFER_TO_HOST_2D and RESOURCE_FLUSH. Unlike ramfb it
 * follows the host window's size, and it's the way to 3D later
 * (VIRTIO_GPU_F_VIRGL).
 *
 * QEMU needs "-device virtio-gpu-device" (virtio-mmio, found by the same
 * slot scan as gui/virtio_input.c), not "virtio-gpu-pci", which is on a
 * bus this driver doesn't probe. Without it everything here returns
 * false and drivers/video/virtiofb.c uses ramfb.
 */

#ifndef GUI_VIRTIO_GPU_H
#define GUI_VIRTIO_GPU_H

#include "types.h"

/* Finds the device and sets up its control queue; false without one. */
bool virtio_gpu_probe(void);

/* The host's display size (QEMU: its window), and a change of it (the
 * event taken, the new size). */
bool virtio_gpu_host_size(uint32_t *w, uint32_t *h);
bool virtio_gpu_resized(uint32_t *w, uint32_t *h);

/* Show fb_addr on the display: width x height 32-bit XRGB pixels, packed
 * (stride = width * 4: TRANSFER_TO_HOST_2D has no stride field), used in
 * place, without a copy. */
bool virtio_gpu_set_mode(void *fb_addr, uint32_t width, uint32_t height);

/* True once virtio_gpu_set_mode() has shown a buffer. */
bool virtio_gpu_available(void);

/* Send a rectangle of that buffer to the display, after it's been drawn
 * into (TRANSFER_TO_HOST_2D + RESOURCE_FLUSH). Nothing without a device. */
void virtio_gpu_flush(int x, int y, int w, int h);

/* The display's EDID base block (128 bytes, checksummed by the parser in
 * drivers/display/edid.h - feed it there for the panel's mm size). False
 * without a virtio-gpu device advertising VIRTIO_GPU_F_EDID (ramfb has
 * none), or when the device wouldn't serve a full block. */
#define VIRTIO_GPU_EDID_SIZE 128
bool virtio_gpu_get_edid(uint8_t out[VIRTIO_GPU_EDID_SIZE]);

void virtio_gpu_shutdown(void);                /* before powering off: the display let go of */

#endif /* GUI_VIRTIO_GPU_H */
