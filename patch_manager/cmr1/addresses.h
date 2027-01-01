/* Colin McRae Rally, SCUS-94474. The first game and the sequel
 * share the scratchpad wrappers and the sector-list layout. */
#define CMR1_FPS_SITE      0x8003ae6c
#define CMR1_MODE          0x800212f0
#define CMR1_WIDE_SITE     0x8003af9c
#define CMR1_DRAW_VIEW     0x80092820
#define CMR1_FLIP_SITE     0x8009687c
#define CMR1_PUT_DISP_ENV  0x800a31dc
#define CMR1_FLIP_ENTRY    0x88
#define CMR1_WIDE_STATE    0x8081c000
#define CMR1_DRAWN         8
#define CMR1_SUBMITTED     12
#define CMR1_DISPLAYED     16
#define CMR1_DISTANCE_SITE 0x80092974
#define CMR1_DRAW_TRACK    0x80091d2c
#define CMR1_COUNT_SITE    0x8008e088
#define CMR1_CAMERA_SITE   0x8008e1a4
#define CMR1_ADD_CAMERA    0x8008e4fc
#define CMR1_DISPLAY       0x800c6814
#define CMR1_STAGE_DISPLAY 0x800d78f8
#define CMR1_STAGE_VIEW    0x800dce80
#define CMR1_VIEWS         0x800c6e58
#define CMR1_PLAYERS       0x800c6f9c
#define CMR1_SINGLE_VIEW(display, size, views, players) \
   ((display) == CMR1_STAGE_DISPLAY && (size) == 0x00f00200 && \
    (views) == 1 && (players) == 1)
#define CMR1_COUNT         0x800c673c
