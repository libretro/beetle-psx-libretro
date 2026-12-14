#ifndef __MDFN_PSX_SIO_H
#define __MDFN_PSX_SIO_H

#include <stdint.h>

#include <libretro.h>

/* The serial port, SIO1 (0x1F801050-0x1F80105F), and the link cable
 * plugged into it through the frontend's link bus
 * (RETRO_ENVIRONMENT_GET_LINK_INTERFACE, protocol "psx-sio") */

void SIO_Write(int32_t timestamp, uint32_t A, uint32_t V);
uint32_t SIO_Read(int32_t timestamp, uint32_t A);
void SIO_Power(void);
int32_t SIO_Update(int32_t timestamp);

int SIO_StateAction(void *data, int load, int data_only);

/* The cable. sio_link_init asks the frontend for its link bus, from
 * retro_init or retro_load_game, and returns false where it has none;
 * sio_link_attach plugs the cable in, from retro_load_game, for a console
 * with PAL or NTSC fields, and
 * sio_link_detach pulls it, from retro_unload_game */
bool sio_link_init(retro_environment_t environ_cb);
void sio_link_attach(bool pal);
void sio_link_detach(void);

/* Each retro_run: before the processor runs, and once it has stopped at
 * timestamp, after ForceEventUpdates */
void sio_link_frame_begin(void);
void sio_link_frame_end(int32_t timestamp);

#endif
