#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
    (void)argc;
    execv("/usr/bin/git", argv);
    fprintf(stderr, "%s: cannot run /usr/bin/git: %s\n", argv[0],
            strerror(errno));
    return 127;
}
