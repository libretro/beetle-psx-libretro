/* The race executable and display can survive into setup and quit.
 * Both the frontend aspect and the guest draw follow the race loop. */
#define TOCA2_PHASE  0x800D6060u
#define TOCA2_SCREEN 0x800D6DC0u
#define TOCA2_RACING(phase, screen) \
   ((phase) == 1 && (screen) != 0x5Du && (screen) != 0x2Fu)

#define TOCA2_PACKETS 0x80860000u
#define TOCA2_STRIDE  0x60000u
#define TOCA2_TRACK_ACTIVE 0x8080C004u
#define TOCA2_TRACK_PORT   0x1F802094u
