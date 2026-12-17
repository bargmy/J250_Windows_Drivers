/* Scheduler-only fixture. Keep real retained references and queue lifetime,
 * substitute draw metadata after wire validation; no GPU consumes these. */
#define J250_TEST_TILE_PAIR 1
#include "../windows/j250_kmd_objects.c"

void ModelTileDraw(J250_RENDER_KMD_ADAPTER *a,ULONG token)
{
    J250_KMD_RENDER_PACKET *p=packet_lookup_locked(a,token);
    struct j250_render_job *job=&p->Payload->Job;
    RtlZeroMemory(job->command,2*sizeof(job->command[0]));
    job->command_count=2;
    job->command[0].word[0]=J250_RENDER_CUSTOM_STATE;
    job->command[0].word[2]=job->references[0];
    job->command[0].word[15]=1;
    job->command[1].word[0]=J250_RENDER_CUSTOM_DRAW;
#ifdef J250_TEST_DIRECT_BLEND
    /* Synthetic attachment tokens only: no backend consumes this fixture. */
    job->command[0].word[3]=0x12345678;
    job->command[0].word[15]=3;
#endif
}
