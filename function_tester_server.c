#include <string.h>

#include "QW/server/qwsvdef.h"

double host_frametime;

int ClipVelocity(vec3_t input, vec3_t normal, vec3_t output, float overbounce);
extern cvar_t sv_maxvelocity;

char *PR_GetString(int num)
{
	(void)num;
	return "";
}

void Con_Printf(char *format, ...)
{
	(void)format;
}

int QW_TestServerClipVelocity(float input[3], float normal[3],
	float output[3], float overbounce)
{
	return ClipVelocity(input, normal, output, overbounce);
}

void QW_TestServerAddGravity(float velocity[3], float gravity,
	float frame_time, float scale)
{
	edict_t ent;

	memset(&ent, 0, sizeof(ent));
	memcpy(ent.v.velocity, velocity, sizeof(ent.v.velocity));
	movevars.gravity = gravity;
	host_frametime = frame_time;
	SV_AddGravity(&ent, scale);
	memcpy(velocity, ent.v.velocity, sizeof(ent.v.velocity));
}

void QW_TestServerCheckVelocity(float velocity[3], float max_velocity)
{
	edict_t ent;

	memset(&ent, 0, sizeof(ent));
	memcpy(ent.v.velocity, velocity, sizeof(ent.v.velocity));
	sv_maxvelocity.value = max_velocity;
	SV_CheckVelocity(&ent);
	memcpy(velocity, ent.v.velocity, sizeof(ent.v.velocity));
}
