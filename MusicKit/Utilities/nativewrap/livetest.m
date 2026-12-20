/*
  livetest.m

  Description:
    Plays notes in real time, as a program with a keyboard would: the conductor
    is clocked and runs in its own thread, and notes are sent from another
    thread at uneven moments. Prints the time in seconds of each, since the
    orchestra started. check.py compares them with when the sound began.

    livetest <delta time>
*/
#import <Foundation/Foundation.h>
#import <MusicKit/MusicKit.h>
#import <MKSynthPatches/Wave1v.h>

extern void DSPMKGetSoundOutFaults(int *gaps, int *lateMessages);

int main(int argc, char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    MKOrchestra *orch = [MKOrchestra new];
    MKSynthInstrument *instrument;
    NSDate *start;
    int i, gaps, late;

    MKSetDeltaT(argc > 1 ? atof(argv[1]) : .01);
    [MKOrchestra setSamplingRate: 22050];
    [MKOrchestra setFastResponse: YES];
    if (![orch open])
        return 1;
    instrument = [[MKSynthInstrument alloc] init];
    [instrument setSynthPatchClass: [Wave1v class]];
    [instrument setSynthPatchCount: 4];
    [MKConductor setFinishWhenEmpty: NO];
    [MKConductor useSeparateThread: YES];
    start = [[NSDate date] retain];
    [orch run];
    [MKConductor startPerformance];
    [NSThread sleepForTimeInterval: .5];
    for (i = 0; i < 12; i++) {
        MKNote *note = [[[MKNote alloc] init] autorelease];
        [note setNoteTag: MKNoteTag()];
        [note setPar: MK_freq toDouble: 500 + 100 * i];
        [note setPar: MK_amp toDouble: .2];
        [note setDur: .1];
        [MKConductor lockPerformance];
        printf("%f\n", -[start timeIntervalSinceNow]);
        [[instrument noteReceiver] receiveNote: note];
        [MKConductor unlockPerformance];
        [NSThread sleepForTimeInterval: .25 + .013 * i];
    }
    [MKConductor lockPerformance];
    [MKConductor finishPerformance];
    [MKConductor unlockPerformance];
    [orch close];
    DSPMKGetSoundOutFaults(&gaps, &late);
    fprintf(stderr, "%d gaps, %d late\n", gaps, late);
    [pool release];
    return 0;
}
