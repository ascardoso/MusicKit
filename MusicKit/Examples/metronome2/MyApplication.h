#import <AppKit/AppKit.h>

@interface MyApplication:NSApplication {
    id	tempoSlider,synthIns,cond,perf;
}

- setTempoFromSlider:sender;
- startStop:sender;

@end
