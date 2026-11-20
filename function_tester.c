#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <float.h>
#include <math.h>

#include "QW/client/quakedef.h"

vec3_t vec3_origin = {0, 0, 0};
int nanmask = 255 << 23;
extern vec3_t player_mins;
extern vec3_t player_maxs;

int PM_ClipVelocity(vec3_t input, vec3_t normal, vec3_t output,
	float overbounce);
void PM_Accelerate(vec3_t wishdir, float wishspeed, float accel);
void PM_AirAccelerate(vec3_t wishdir, float wishspeed, float accel);
void PM_Friction(void);
extern float frametime;

int QW_TestServerClipVelocity(float input[3], float normal[3],
	float output[3], float overbounce);
void QW_TestServerAddGravity(float velocity[3], float gravity,
	float frame_time, float scale);
void QW_TestServerCheckVelocity(float velocity[3], float max_velocity);

void Sys_Error(char *format, ...)
{
	va_list args;

	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fputc('\n', stderr);
	abort();
}

void Con_DPrintf(char *format, ...)
{
	va_list args;

	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
}

static int read_float(const char *prompt, float *value)
{
	printf("%s", prompt);
	return scanf("%f", value) == 1;
}

static int read_int(const char *prompt, int *value)
{
	printf("%s", prompt);
	return scanf("%d", value) == 1;
}

static int read_vec3(const char *prompt, vec3_t value)
{
	printf("%s (x y z): ", prompt);
	return scanf("%f %f %f", &value[0], &value[1], &value[2]) == 3;
}

#define MAX_TEST_VELOCITY 2000.0f
#define MAX_TEST_MOVESPEED 320.0f
#define MAX_TEST_FRAMETIME 0.1f
#define MAX_TEST_POSITION 32768.0f

static float clamp_float(const char *name, float value, float minimum,
	float maximum)
{
	float clamped;

	if (!isfinite(value))
	{
		clamped = value < 0 ? minimum : maximum;
		printf("  %s: non-finite value clamped to %.3f\n", name, clamped);
		return clamped;
	}

	clamped = value;
	if (clamped < minimum)
		clamped = minimum;
	else if (clamped > maximum)
		clamped = maximum;

	if (clamped != value)
		printf("  %s: %.3f clamped to %.3f\n", name, value, clamped);
	return clamped;
}

static int read_float_range(const char *prompt, float *value, float minimum,
	float maximum)
{
	if (!read_float(prompt, value))
		return 0;
	*value = clamp_float(prompt, *value, minimum, maximum);
	return 1;
}

static int read_int_range(const char *prompt, int *value, int minimum,
	int maximum)
{
	if (!read_int(prompt, value))
		return 0;
	if (*value < minimum)
	{
		printf("  %s %d clamped to %d\n", prompt, *value, minimum);
		*value = minimum;
	}
	else if (*value > maximum)
	{
		printf("  %s %d clamped to %d\n", prompt, *value, maximum);
		*value = maximum;
	}
	return 1;
}

static int read_vec3_range(const char *prompt, vec3_t value, float minimum,
	float maximum)
{
	int i;

	if (!read_vec3(prompt, value))
		return 0;
	for (i = 0; i < 3; i++)
		value[i] = clamp_float(prompt, value[i], minimum, maximum);
	return 1;
}

static void print_vec3(const char *label, vec3_t value)
{
	printf("%s: (%.3f, %.3f, %.3f)\n", label,
		value[0], value[1], value[2]);
}

static float vec3_dot(vec3_t a, vec3_t b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void print_clip_calculation(vec3_t input, vec3_t normal,
	float overbounce, vec3_t output)
{
	float dot = vec3_dot(input, normal);
	float backoff = dot * overbounce;
	int i;

	printf("Calculation:\n");
	printf("  dot(input, normal) = (%.3f*%.3f) + (%.3f*%.3f) + (%.3f*%.3f) = %.3f\n",
		input[0], normal[0], input[1], normal[1],
		input[2], normal[2], dot);
	printf("  backoff = dot * overbounce = %.3f * %.3f = %.3f\n",
		dot, overbounce, backoff);
	for (i = 0; i < 3; i++)
		printf("  output[%d] = input[%d] - normal[%d]*backoff = %.3f - %.3f*%.3f = %.3f\n",
			i, i, i, input[i], normal[i], backoff, output[i]);
	printf("  Values from -0.100 to 0.100 are snapped to 0.\n");
}

static void print_acceleration_calculation(vec3_t initial_velocity,
	vec3_t direction, float wishspeed, float accel,
	vec3_t resulting_velocity)
{
	float current_speed = vec3_dot(initial_velocity, direction);
	float add_speed = wishspeed - current_speed;
	float accel_speed = accel * frametime * wishspeed;
	int i;

	if (pmove.dead)
	{
		printf("Calculation: dead: function returns without changing velocity.\n");
		print_vec3("Velocity", resulting_velocity);
		return;
	}
	if (pmove.waterjumptime)
	{
		printf("Calculation: water-jump time active: function returns without changing velocity.\n");
		print_vec3("Velocity", resulting_velocity);
		return;
	}

	if (add_speed <= 0)
		accel_speed = 0;
	else if (accel_speed > add_speed)
		accel_speed = add_speed;

	printf("Calculation:\n");
	printf("  currentspeed = dot(initial velocity, wish direction) = %.3f\n",
		current_speed);
	printf("  addspeed = wishspeed - currentspeed = %.3f - %.3f = %.3f\n",
		wishspeed, current_speed, add_speed);
	printf("  accelspeed = min(accel * frametime * wishspeed, addspeed)\n");
	printf("              = min(%.3f * %.3f * %.3f, %.3f) = %.3f\n",
		accel, frametime, wishspeed, add_speed, accel_speed);
	for (i = 0; i < 3; i++)
		printf("  velocity[%d] = %.3f + %.3f*%.3f = %.3f\n",
			i, initial_velocity[i], accel_speed, direction[i],
			resulting_velocity[i]);
}

static void print_air_acceleration_calculation(vec3_t initial_velocity,
	vec3_t direction, float wishspeed, float accel,
	vec3_t resulting_velocity)
{
	float capped_wishspeed = wishspeed > 30 ? 30 : wishspeed;
	float current_speed = vec3_dot(initial_velocity, direction);
	float add_speed = capped_wishspeed - current_speed;
	float accel_speed = accel * wishspeed * frametime;
	int i;

	if (pmove.dead)
	{
		printf("Calculation: dead: function returns without changing velocity.\n");
		print_vec3("Velocity", resulting_velocity);
		return;
	}
	if (pmove.waterjumptime)
	{
		printf("Calculation: water-jump time active: function returns without changing velocity.\n");
		print_vec3("Velocity", resulting_velocity);
		return;
	}

	if (add_speed <= 0)
		accel_speed = 0;
	else if (accel_speed > add_speed)
		accel_speed = add_speed;

	printf("Calculation:\n");
	printf("  wishspd = min(wishspeed, 30) = min(%.3f, 30) = %.3f\n",
		wishspeed, capped_wishspeed);
	printf("  currentspeed = dot(initial velocity, wish direction) = %.3f\n",
		current_speed);
	printf("  addspeed = wishspd - currentspeed = %.3f - %.3f = %.3f\n",
		capped_wishspeed, current_speed, add_speed);
	printf("  accelspeed = min(accel * wishspeed * frametime, addspeed)\n");
	printf("              = min(%.3f * %.3f * %.3f, %.3f) = %.3f\n",
		accel, wishspeed, frametime, add_speed, accel_speed);
	for (i = 0; i < 3; i++)
		printf("  velocity[%d] = %.3f + %.3f*%.3f = %.3f\n",
			i, initial_velocity[i], accel_speed, direction[i],
			resulting_velocity[i]);
}

static int valid_bounds(vec3_t mins, vec3_t maxs, const char *label)
{
	int i;

	for (i = 0; i < 3; i++)
	{
		if (mins[i] > maxs[i])
		{
			fprintf(stderr, "%s minimum bounds must not exceed maximum bounds.\n",
				label);
			return 0;
		}
	}

	return 1;
}

int main(void)
{
	int choice, blocked;
	float overbounce, wishspeed;
	vec3_t input, normal, output, direction;

menu:
	printf("Choose a function to test:\n");
	printf("0. Quit\n");
	printf("1. PM_ClipVelocity\n");
	printf("2. PM_Accelerate\n");
	printf("3. PM_AirAccelerate\n");
	printf("4. PM_Friction\n");
	printf("5. PM_PlayerMove collision trace\n");
	printf("6. Server ClipVelocity\n");
	printf("7. Server gravity\n");
	printf("8. Server velocity maximum/minimum clamp\n");
	printf("Selection: ");
	if (!read_int_range("", &choice, 0, 8))
		goto invalid_input;
	if (choice == 0)
		return 0;

	if (choice == 1)
	{
		if (!read_vec3_range("Input velocity", input,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_vec3_range("Collision normal", normal, -1.0f, 1.0f)
			|| !read_float_range("Overbounce: ", &overbounce, 0.0f, 10.0f))
			goto invalid_input;

		blocked = PM_ClipVelocity(input, normal, output, overbounce);
		print_clip_calculation(input, normal, overbounce, output);
		print_vec3("Output velocity", output);
		printf("Blocked flags: %d (1=floor, 2=wall/step)\n", blocked);
	}
	else if (choice == 2 || choice == 3)
	{
		int dead;
		vec3_t initial_velocity;

		if (!read_vec3_range("Initial velocity", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_vec3_range("Wish direction", direction, -1.0f, 1.0f)
			|| !read_float_range("Wish speed: ", &wishspeed, 0.0f,
				MAX_TEST_MOVESPEED)
			|| !read_float_range("Acceleration: ", &movevars.accelerate,
				0.0f, 1000.0f)
			|| !read_float_range("Frame time in seconds: ", &frametime,
				0.0f, MAX_TEST_FRAMETIME)
			|| !read_float_range("Water-jump time (0 for none): ",
				&pmove.waterjumptime, 0.0f, MAX_TEST_FRAMETIME)
			|| !read_int_range("Dead (0=no, 1=yes): ", &dead, 0, 1))
			goto invalid_input;

		VectorCopy(pmove.velocity, initial_velocity);
		pmove.dead = dead != 0;
		if (choice == 2)
		{
			PM_Accelerate(direction, wishspeed, movevars.accelerate);
			print_acceleration_calculation(initial_velocity, direction,
				wishspeed, movevars.accelerate, pmove.velocity);
		}
		else
		{
			PM_AirAccelerate(direction, wishspeed, movevars.accelerate);
			print_air_acceleration_calculation(initial_velocity, direction,
				wishspeed, movevars.accelerate, pmove.velocity);
		}
		print_vec3("Resulting velocity", pmove.velocity);
	}
	else if (choice == 4)
	{
		vec3_t initial_velocity;
		float speed, drop, friction, control, newspeed;

		if (!read_vec3_range("Initial velocity", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_float_range("Frame time in seconds: ", &frametime,
				0.0f, MAX_TEST_FRAMETIME)
			|| !read_float_range("Ground friction: ", &movevars.friction,
				0.0f, 1000.0f)
			|| !read_float_range("Water friction: ",
				&movevars.waterfriction, 0.0f, 1000.0f)
			|| !read_float_range("Stop speed: ", &movevars.stopspeed,
				0.0f, MAX_TEST_MOVESPEED)
			|| !read_int_range("Water level (0-3): ", &waterlevel, 0, 3)
			|| !read_int_range("On ground (0=no, 1=yes): ", &onground,
				0, 1))
			goto invalid_input;

		VectorCopy(pmove.velocity, initial_velocity);
		pmove.waterjumptime = 0;
		onground = onground ? 0 : -1;
		speed = sqrt(initial_velocity[0] * initial_velocity[0]
			+ initial_velocity[1] * initial_velocity[1]
			+ initial_velocity[2] * initial_velocity[2]);
		friction = movevars.friction;
		drop = 0;
		PM_Friction();

		printf("Calculation:\n");
		printf("  speed = sqrt(vx^2 + vy^2 + vz^2) = %.3f\n", speed);
		if (speed < 1)
		{
			printf("  speed < 1: vx and vy are set to 0; vz is unchanged.\n");
		}
		else
		{
			if (waterlevel >= 2)
			{
				drop = speed * movevars.waterfriction * waterlevel * frametime;
				printf("  water drop = speed * waterfriction * waterlevel * frametime\n");
				printf("             = %.3f * %.3f * %d * %.3f = %.3f\n",
					speed, movevars.waterfriction, waterlevel, frametime, drop);
			}
			else if (onground != -1)
			{
				control = speed < movevars.stopspeed ? movevars.stopspeed : speed;
				drop = control * friction * frametime;
				printf("  control = max(speed, stopspeed) = max(%.3f, %.3f) = %.3f\n",
					speed, movevars.stopspeed, control);
				printf("  ground drop = control * friction * frametime = %.3f\n", drop);
			}
			else
				printf("  no ground or water friction; drop = 0.\n");

			newspeed = speed - drop;
			if (newspeed < 0)
				newspeed = 0;
			newspeed /= speed;
			printf("  newspeed = max(speed - drop, 0) / speed = %.3f\n", newspeed);
			printf("  resulting velocity = initial velocity * newspeed\n");
		}
		print_vec3("Resulting velocity", pmove.velocity);
	}
	else if (choice == 5)
	{
		pmtrace_t trace;
		physent_t *world = &pmove.physents[0];
		vec3_t start, end;
		vec3_t movement;

		if (!read_vec3_range("Obstacle origin", world->origin,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Obstacle minimum bounds", world->mins,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Obstacle maximum bounds", world->maxs,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Player minimum bounds", player_mins,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Player maximum bounds", player_maxs,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Player start position", start,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| !read_vec3_range("Player end position", end,
				-MAX_TEST_POSITION, MAX_TEST_POSITION))
			goto invalid_input;
		if (!valid_bounds(world->mins, world->maxs, "Obstacle")
			|| !valid_bounds(player_mins, player_maxs, "Player"))
			return 1;

		world->model = NULL;
		pmove.numphysent = 1;
		Pmove_Init();
		trace = PM_PlayerMove(start, end);
		movement[0] = end[0] - start[0];
		movement[1] = end[1] - start[1];
		movement[2] = end[2] - start[2];
		printf("Calculation:\n");
		printf("  movement = end - start = (%.3f, %.3f, %.3f)\n",
			movement[0], movement[1], movement[2]);
		printf("  recursive hull trace returns the earliest collision fraction,\n");
		printf("  and trace end = start + movement * fraction = (%.3f, %.3f, %.3f)\n",
			start[0] + movement[0] * trace.fraction,
			start[1] + movement[1] * trace.fraction,
			start[2] + movement[2] * trace.fraction);
		printf("Trace fraction: %.3f\n", trace.fraction);
		print_vec3("Trace end position", trace.endpos);
		printf("Start solid: %s\n", trace.startsolid ? "yes" : "no");
		printf("All solid: %s\n", trace.allsolid ? "yes" : "no");
		printf("Hit entity index: %d\n", trace.ent);
	}
	else if (choice == 6)
	{
		if (!read_vec3_range("Input velocity", input,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_vec3_range("Collision normal", normal, -1.0f, 1.0f)
			|| !read_float_range("Overbounce: ", &overbounce, 0.0f, 10.0f))
			goto invalid_input;

		blocked = QW_TestServerClipVelocity(input, normal, output, overbounce);
		print_clip_calculation(input, normal, overbounce, output);
		print_vec3("Output velocity", output);
		printf("Blocked flags: %d (1=floor, 2=wall/step)\n", blocked);
	}
	else if (choice == 7)
	{
		float gravity, frame_time, scale;
		vec3_t initial_velocity;

		if (!read_vec3_range("Initial velocity", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_float_range("Gravity: ", &gravity, 0.0f, 10000.0f)
			|| !read_float_range("Frame time in seconds: ", &frame_time,
				0.0f, MAX_TEST_FRAMETIME)
			|| !read_float_range("Gravity scale: ", &scale, -10.0f, 10.0f))
			goto invalid_input;

		VectorCopy(pmove.velocity, initial_velocity);
		QW_TestServerAddGravity(pmove.velocity, gravity, frame_time, scale);
		printf("Calculation:\n");
		printf("  vz = vz - scale * gravity * frametime\n");
		printf("     = %.3f - %.3f * %.3f * %.3f = %.3f\n",
			initial_velocity[2], scale, gravity, frame_time,
			pmove.velocity[2]);
		printf("  vx and vy are unchanged.\n");
		print_vec3("Resulting velocity", pmove.velocity);
	}
	else if (choice == 8)
	{
		float max_velocity;
		vec3_t initial_velocity;
		int i;

		if (!read_vec3_range("Initial velocity", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| !read_float_range("Maximum velocity: ", &max_velocity,
				0.0f, MAX_TEST_VELOCITY))
			goto invalid_input;

		VectorCopy(pmove.velocity, initial_velocity);
		QW_TestServerCheckVelocity(pmove.velocity, max_velocity);
		printf("Velocity bounds: [%.3f, %.3f]\n",
			-max_velocity, max_velocity);
		printf("Calculation:\n");
		for (i = 0; i < 3; i++)
		{
			printf("  axis[%d]: ", i);
			if (initial_velocity[i] > max_velocity)
				printf("%.3f -> max %.3f\n",
					initial_velocity[i], pmove.velocity[i]);
			else if (initial_velocity[i] < -max_velocity)
				printf("%.3f -> min %.3f\n",
					initial_velocity[i], pmove.velocity[i]);
			else
				printf("%.3f -> unchanged %.3f\n",
					initial_velocity[i], pmove.velocity[i]);
		}
		print_vec3("Resulting velocity", pmove.velocity);
	}
	else
	{
		printf("Invalid selection.\n");
		goto menu;
	}

	printf("\n");
	goto menu;

invalid_input:
	fprintf(stderr, "Invalid or missing input; enter numeric values.\n");
	return 1;
}
