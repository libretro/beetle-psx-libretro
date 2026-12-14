/* Burning Road, every version. Built for the R3000 by generate.py, which
 * passes the version's addresses (BR_*), and kept in patch memory. */

#define GAME_OPEN ((int (*)(const char *, int))BR_CARD_OPEN)
#define GAME_WRITE ((int (*)(int, const void *, int))BR_CARD_WRITE)
#define GAME_CLOSE ((int (*)(int))BR_CARD_CLOSE)
#define GAME_SAVE_EXISTS ((int (*)(void))BR_SAVE_EXISTS)
#define OPEN_FOR_WRITE 2

int open_save_file(const char *path, int mode)
{
   /* Use the same card directory scan as the overwrite prompt. The
    * game's create, close and reopen sequence can then proceed in place. */
   if (GAME_SAVE_EXISTS())
      mode = OPEN_FOR_WRITE;
   return GAME_OPEN(path, mode);
}

int write_save_block(int fd, const void *data, int length)
{
   const int written = GAME_WRITE(fd, data, length);
   /* The game only closes the descriptor after a full write. Release it
    * on error too, before the game's retry opens the file again. */
   if (written != length)
      GAME_CLOSE(fd);
   return written;
}
