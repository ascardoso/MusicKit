#ifndef __MK_EnvySimplified_H___
#define __MK_EnvySimplified_H___
#import <MusicKit/MusicKit.h>

/* Interface for example SynthPatch EnvySimplified. */
@interface EnvySimplified:MKSynthPatch
{
}

+ patchTemplateFor:aNote;
- noteOnSelf:aNote;
- (double)noteOffSelf:aNote;
- noteEndSelf;
- init;

@end

#endif
