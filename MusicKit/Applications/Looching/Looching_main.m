#import <AppKit/AppKit.h>

extern int LoochingChild(const char *argv[]);

int main(int argc, const char *argv[]) {
    if (argc == 8 && strcmp(argv[1], "-looch") == 0)
	return LoochingChild(argv);
    return NSApplicationMain(argc, argv);
}
