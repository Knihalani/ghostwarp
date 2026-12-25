/* start - loads libghostwarp.so, asks for the device and ends: what every program pays before its first kernel. Linked with both forms of the library. */
#include "ghostwarp/ghostwarp.h"

int main(int argc, char** argv) {
  gwDeviceInfo info = {sizeof info};
  (void)argv;
  if (argc == 1) return 0;           /* loading only */
  (void)gwDeviceGetInfo(&info);      /* a stub library may refuse: the time counts anyway */
  return 0;
}
