#import <AppKit/AppKit.h>
#import <MusicKit/MusicKit.h>
#import <MKSynthPatches/Pluck.h>
#import "SimplePerformer.h"
#import "MyApplication.h"

@implementation MyApplication

- setTempoFromSlider:sender {
    [MKConductor lockPerformance];
    [cond setTempo:[sender doubleValue]];
    [MKConductor unlockPerformance];
    return self;
}

/* Invoked once, when the application has started. */
- (void) finishLaunching
{
    [super finishLaunching];
    [MKOrchestra setTimed:YES];             /* Use the DSP 'clock' */
    [MKOrchestra new];                      /* Create Orchestra for all DSPs */
    MKSetDeltaT(1.0);                     /* Scheduler advance   */
    [MKConductor setFinishWhenEmpty:NO];    /* Keep going forever  */
    cond = [MKConductor defaultConductor];
    perf = [[SimplePerformer alloc] init];
    synthIns = [[MKSynthInstrument alloc] init];
    [[synthIns noteReceiver] connect:[perf noteSender]];
    [synthIns setSynthPatchClass:[Pluck class]];
}	

- startStop:sender {
    if ([MKConductor inPerformance]) {
	[MKConductor lockPerformance];
	[MKConductor finishPerformance];
	[MKConductor unlockPerformance];
	[MKOrchestra close];
    } else {
	[MKOrchestra open];
	[perf activate];
	[MKOrchestra run]; 
	[MKConductor startPerformance];	    
    }
    return self;
}

- pause:sender {  /* Assumes we're performing and active. */
    [perf pause];
    return self;
}

- resume:sender {  /* Assumes we're performing and paused. */
    [perf resume];
    return self;
}

@end
