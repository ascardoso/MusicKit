// $Id$

#import <AppKit/AppKit.h>
#import <MusicKit/MusicKit.h>
#ifdef NeXT
#import <synthpatches/Pluck.h> // TODO: MOXS MusicKit can't compile synthpatches yet.
#endif
#import "PlayScore.h"
#import "Distributor.h"
#import "Document.h"
#import "PartView.h"
#import "TadPole.h"

@implementation Distributor

- init
{
	[super init];
	if (!scorePlayer) scorePlayer = [[PlayScore alloc] init];
	docList = [[NSMutableArray alloc] init];
	return self;
}

- setTadList:theList
{
	tadList = theList;
	return self;
}

- returnTadList
{
	return tadList;
}

- (void)newDoc:sender
{
     
}

- (void)openDoc:sender
{
	NSArray *fileTypes = [NSArray arrayWithObjects: @"score", @"playscore", nil];

        if (!scorePlayer) scorePlayer = [[PlayScore alloc] init];
	if (!openPanel)
		openPanel = [NSOpenPanel openPanel];
	[openPanel setAllowsMultipleSelection:NO];
        if (![openPanel runModalForDirectory:@"" file:@"" types:fileTypes])
		return;
	[self openScorefile:[openPanel filename]];
}

- (BOOL)openScorefile:(NSString *)filename
{
	MKScore *aScore = [[MKScore alloc] init];
	Document *newDoc;

	if (![aScore readScorefile:filename]) {
		NSRunAlertPanel(@"PianoRoll", [@"Can't find scorefile " stringByAppendingString: filename], @"OK", nil, nil);
		[aScore release];
		return NO;
	}
	if ([[aScore parts] count] == 0) {
		NSRunAlertPanel(@"PianoRoll", @"No parts in file.", @"OK", nil, nil);
		[aScore release];
		return NO;
	}
	newDoc = [[Document alloc] initWithScore:aScore];
	[aScore release];
	[newDoc setName:filename];
	[[newDoc docWindow] setTitleWithRepresentedFilename:filename];
	[docList addObject:newDoc];
	return YES;
}

/* For scorefiles that are opened from the Finder. */
- (void) awakeFromNib
{
	[NSApp setDelegate:(id) self];
}

- (BOOL) application:(NSApplication *)app openFile:(NSString *)filename
{
	return [self openScorefile:filename];
}

- (void)saveDocAs:sender
{
        MKScore *aScore;
	
	aScore = [[self findCurrent] whatScore];
	if (!aScore)
		return;
	if (!savePanel)
		savePanel = [NSSavePanel savePanel];
	if (![savePanel runModal]) {
		NSRunAlertPanel(@"PianoRoll", @"Error with save panel.", @"OK", nil, nil);
		return;
	}
	[aScore writeScorefile:[savePanel filename]]; 
}

- (void)play:sender 
{
	MKScore *aScore;
	
	aScore = [[self findCurrent] whatScore];
	if (aScore) {
		[scorePlayer setUpPlay:aScore];
		[scorePlayer play:aScore];
	} 
}

- (void)stopPlay:sender
{
	[scorePlayer stop];
}


- (void)saveDoc:sender
{
	id aDoc;
	
	aDoc = [self findCurrent];
	if (!aDoc)
		return;
	[[aDoc whatScore] writeScorefile:[aDoc whatName]]; 
}

- (void)closeDoc:sender
{
	id aDoc;
	
	aDoc = [self findCurrent];
	if (!aDoc)
		return;
	[[aDoc docWindow] close];
	[[aDoc whatScore] release];
	[[aDoc whatName] release]; 
}

- (void) showInfo: sender
{
    if (!infoPanel) /* or some reason the info panel does not load as simply "Info" */
	    [NSBundle loadNibNamed: @"Info-macosx" owner: self];
    [infoPanel makeKeyAndOrderFront: self]; 
}

- (void) showHelp: sender
{
    if (!helpPanel)
	    [NSBundle loadNibNamed: @"Help-macosx" owner: self];
    [helpPanel makeKeyAndOrderFront: self]; 
}

- (Document *) findCurrent
{
	int i;
	id aDoc;
	
	for (i = 0; i < [docList count]; i++) {
		aDoc = [docList objectAtIndex:i];
		if ([aDoc isCurrent])
			return aDoc;
	}
	NSRunAlertPanel(@"findCurrent", @"Can't find current document.", @"OK", nil, nil);
	return nil;
}


@end
