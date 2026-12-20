#pragma once

// `pollen-msg dmenu`: sends stdin lines to the running desktop over the dmenu socket,
// waits for the pick and prints it. Returns 1 when cancelled or on error.
int runDmenu(int argc, char* argv[]);
