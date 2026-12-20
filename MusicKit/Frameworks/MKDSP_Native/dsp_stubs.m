#import "DSPObject_stubs.h"

/* sbrandon: for explanation of the MKDSP_API, see below */

#if 0
MKDSP_API int _DSPError1(
    int errorcode,
    char *msg,
    char *arg)
{
    return 0;
}

MKDSP_API int _DSPError(
    int errorcode,
    char *msg)
{
    return 0;
}

int DSPEnableErrorFile(const char *fn)
{
    return 0;
}
#endif

FILE *DSPGetSimulatorFP(void)
{
    return 0;
}


#if 0
const char *DSPMemoryNames(int memSpaceNo)
{
return 0;
}
#endif

  /* Memory spaces (N,X,Y,L,P) */
#if 0
int	DSPLCtoMS[DSP_LC_NUM] = {0,1,1,1,2,2,2,3,3,3,4,4,4};
#endif

 int DSPBootFile(char *fn)
{
return 0;
}


 int DSPCloseCommandsFile(DSPFix48 *endTimeStamp)
{
return 0;
}

#if 0
 int DSPCloseErrorFP(void)
{
return 0;
}
#endif

 int DSPCloseSaveState(void)
{
return 0;
}


 int DSPCloseSimulatorFile(void)
{
return 0;
}


 int DSPCloseWhoFile(void)
{
return 0;
}


#if 0
int	 DSPErrorNo = 0;	/* Last DSP error */
#endif

 int DSPHostMessage(int msg)
{
return 0;
}


 int DSPIsSavingCommands(void)
{
return 0;
}


 int DSPIsSavingCommandsOnly(void)
{
return 0;
}


 int DSPMKCallTimedV(DSPFix48 *aTimeStampP,int hm_opcode,int nArgs,...)
{
return 0;
}


 int DSPMKDisableAtomicTimed(DSPFix48 *aTimeStampP)
{
return 0;
}


 int DSPMKDisableBlockingOnTMQEmptyTimed(DSPFix48 *aTimeStampP)
{
return 0;
}


 int DSPMKEnableAtomicTimed(DSPFix48 *aTimeStampP)
{
return 0;
}


 int DSPMKEnableBlockingOnTMQEmptyTimed(DSPFix48 *aTimeStampP)
{
return 0;
}


 int DSPMKEnableReadData(void)
{
return 0;
}


 int DSPMKEnableSSIReadData(void)
{
return 0;
}


 int DSPMKEnableSSISoundOut(void)
{
return 0;
}


 int DSPMKEnableSmallBuffers(void)
{
return 0;
}


 int DSPMKEnableSoundOut(void)
{
return 0;
}


 int DSPMKFlushTimedMessages(void)
{
return 0;
}


 int DSPMKPauseReadDataTimed(DSPTimeStamp *aTimeStampP)
{
return 0;
}

 
int DSPMKResumeReadDataTimed(DSPTimeStamp *aTimeStampP)
{
return 0;
}


int DSPMKSetReadDataFile(const char *fn)
{
return 0;
}


int DSPMKStartReadDataTimed(DSPTimeStamp *aTimeStampP)
{
return 0;
}


int DSPMKStartReaders(void)
{
return 0;
}


int DSPMKStartSSIReadData(void)
{
return 0;
}


int DSPMKStartSoundOut(void)
{
return 0;
}


int DSPMKStopMsgReader(void)
{
return 0;
}


int DSPOpenCommandsFile(const char *fn)
{
return 0;
}


int DSPOpenSimulatorFile(char *fn)
{
return 0;
}

			
int DSPSetSystem(DSPLoadSpec *system)
{
return 0;
}


int DSPSetTimedZeroNoFlush(int yesOrNo)
{
return 0;
}


int DSPWriteSCI(unsigned char value, DSPSCITXReg reg)
{
return 0;
}

int _DSPRelocate()
{
return 0;
}


int _DSPRelocateUser()
{
return 0;
}


#if 0
int _DSPErrorV(int errorcode,char *fmt,...)
{
return 0;
}
#endif

int DSPSetHostMessageMode(void)
{
return 0;
}


