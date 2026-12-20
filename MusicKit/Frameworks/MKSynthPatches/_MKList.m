#import "_MKList.h"

@implementation _MKList

-init
{
	int i;
	self = [super init];
	theList = (id *)malloc(6 * sizeof(id));
	for (i=0;i<6;i++) {
		theList[i] = nil;
	}
	return self;
}
-(id)objectAtIndex:(int)indx
{
	if (indx < 0 || indx > 5) return nil;
	return theList[indx];
}

-(id *)baseAddress
{
	return theList;
}

-(void)dealloc
{
	free(theList);
	[super dealloc];
}

@end