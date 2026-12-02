#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <float.h>
#include <math.h>
#include <string.h>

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
	char input[256];

	printf("%s", prompt);
	if (!fgets(input, sizeof(input), stdin))
		return 0;
	if (strspn(input, " \t\r\n") == strlen(input))
		return 1;
	return sscanf(input, "%f", value) == 1;
}

static int read_int(const char *prompt, int *value)
{
	char input[256];

	printf("%s", prompt);
	if (!fgets(input, sizeof(input), stdin))
		return 0;
	if (strspn(input, " \t\r\n") == strlen(input))
		return 1;
	return sscanf(input, "%d", value) == 1;
}

static int read_vec3(const char *prompt, vec3_t value)
{
	char input[256];

	printf("%s\n  Enter three numbers separated by spaces (x y z): ", prompt);
	if (!fgets(input, sizeof(input), stdin))
		return 0;
	if (strspn(input, " \t\r\n") == strlen(input))
		return 1;
	return sscanf(input, "%f %f %f", &value[0], &value[1], &value[2]) == 3;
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
	char ranged_prompt[256];
	float default_value = *value;

	snprintf(ranged_prompt, sizeof(ranged_prompt),
		"%s (allowed range: %.3g to %.3g; default: %.3g): ",
		prompt, minimum, maximum, default_value);
	if (!read_float(ranged_prompt, value))
		return 0;
	*value = clamp_float(prompt, *value, minimum, maximum);
	return 1;
}

static int read_int_range(const char *prompt, int *value, int minimum,
	int maximum)
{
	char ranged_prompt[256];
	int default_value = *value;

	snprintf(ranged_prompt, sizeof(ranged_prompt), "%s", prompt);
	if (minimum != maximum)
	{
		snprintf(ranged_prompt, sizeof(ranged_prompt),
			"%s (allowed range: %d to %d; default: %d): ",
			prompt, minimum, maximum, default_value);
	}
	if (!read_int(ranged_prompt, value))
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
	char ranged_prompt[512];
	vec3_t default_value;

	VectorCopy(value, default_value);
	snprintf(ranged_prompt, sizeof(ranged_prompt),
		"%s (allowed range for each axis: %.3g to %.3g; default: %.3g %.3g %.3g)",
		prompt, minimum, maximum,
		default_value[0], default_value[1], default_value[2]);
	if (!read_vec3(ranged_prompt, value))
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

static void print_value_usage(const char *usage)
{
	printf("  Used for: %s\n", usage);
}

int main(void)
{
	int choice = 1, blocked;
	float overbounce = 1.0f, wishspeed = 320.0f;
	vec3_t input, normal, output, direction;

	input[0] = input[1] = input[2] = 0;
	normal[0] = normal[1] = normal[2] = 0;
	normal[2] = 1;
	direction[0] = 1;
	direction[1] = direction[2] = 0;
	pmove.velocity[0] = pmove.velocity[1] = pmove.velocity[2] = 0;
	movevars.accelerate = 10.0f;
	movevars.friction = 4.0f;
	movevars.waterfriction = 4.0f;
	movevars.stopspeed = 100.0f;
	frametime = 0.013f;
	pmove.waterjumptime = 0.0f;
	waterlevel = 0;
	onground = 1;

menu:
	printf("Choose a function to test:\n");
	printf("0. Quit\n");
	printf("1. Slide velocity away from a surface (PM_ClipVelocity)\n");
	printf("2. Accelerate on the ground (PM_Accelerate)\n");
	printf("3. Accelerate in the air (PM_AirAccelerate)\n");
	printf("4. Slow down with friction (PM_Friction)\n");
	printf("5. Trace a player move for collisions (PM_PlayerMove)\n");
	printf("6. Slide server velocity away from a surface\n");
	printf("7. Apply gravity to server velocity\n");
	printf("8. Clamp each velocity axis to a maximum speed\n");
	print_value_usage("choosing which function will run");
	if (!read_int_range("Selection", &choice, 0, 8))
		goto invalid_input;
	if (choice == 0)
		return 0;

	if (choice == 1)
	{
		input[0] = input[1] = input[2] = 0;
		normal[0] = normal[1] = 0;
		normal[2] = 1;
		overbounce = 1.0f;
		print_value_usage("the velocity that will be reflected or pushed away");
		if (!read_vec3_range("Input velocity (units per second)", input,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("describing the surface direction used to calculate reflection"), 0)
			|| !read_vec3_range("Surface normal (use -1 to 1 per axis)", normal, -1.0f, 1.0f)
			|| (print_value_usage("controlling how strongly the velocity reflects away from the surface"), 0)
			|| !read_float_range("Overbounce (1.0 keeps speed)", &overbounce, 0.0f, 10.0f))
			goto invalid_input;

		blocked = PM_ClipVelocity(input, normal, output, overbounce);
		print_clip_calculation(input, normal, overbounce, output);
		print_vec3("Output velocity", output);
		printf("Blocked flags: %d (1=floor, 2=wall/step)\n", blocked);
	}
	else if (choice == 2 || choice == 3)
	{
		int dead = 0;
		vec3_t initial_velocity;

		pmove.velocity[0] = pmove.velocity[1] = pmove.velocity[2] = 0;
		direction[0] = 1;
		direction[1] = direction[2] = 0;
		wishspeed = 320.0f;
		movevars.accelerate = 10.0f;
		frametime = 0.013f;
		pmove.waterjumptime = 0.0f;
		print_value_usage("the player's starting velocity before acceleration");
		if (!read_vec3_range("Initial velocity (units per second)", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("the direction the player wants to move"), 0)
			|| !read_vec3_range("Wish direction (use -1 to 1 per axis)", direction, -1.0f, 1.0f)
			|| (print_value_usage("the target horizontal or air movement speed"), 0)
			|| !read_float_range("Desired movement speed (units per second)", &wishspeed, 0.0f,
				MAX_TEST_MOVESPEED)
			|| (print_value_usage("how quickly the player's velocity is allowed to change"), 0)
			|| !read_float_range("Acceleration strength", &movevars.accelerate,
				0.0f, 1000.0f)
			|| (print_value_usage("how much real time one movement step represents"), 0)
			|| !read_float_range("Frame time (seconds)", &frametime,
				0.0f, MAX_TEST_FRAMETIME)
			|| (print_value_usage("whether acceleration should stop for a water-jump state"), 0)
			|| !read_float_range("Water-jump time (0 for none; seconds)",
				&pmove.waterjumptime, 0.0f, MAX_TEST_FRAMETIME)
			|| (print_value_usage("whether the player is dead and should not accelerate"), 0)
			|| !read_int_range("Dead player (0=no, 1=yes)", &dead, 0, 1))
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

		pmove.velocity[0] = pmove.velocity[1] = pmove.velocity[2] = 0;
		frametime = 0.013f;
		movevars.friction = 4.0f;
		movevars.waterfriction = 4.0f;
		movevars.stopspeed = 100.0f;
		waterlevel = 0;
		onground = 1;
		print_value_usage("the player's starting velocity before friction is applied");
		if (!read_vec3_range("Initial velocity (units per second)", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("how long the friction effect lasts"), 0)
			|| !read_float_range("Frame time (seconds)", &frametime,
				0.0f, MAX_TEST_FRAMETIME)
			|| (print_value_usage("how strongly friction slows movement on the ground"), 0)
			|| !read_float_range("Ground friction strength", &movevars.friction,
				0.0f, 1000.0f)
			|| (print_value_usage("how strongly friction slows movement in water"), 0)
			|| !read_float_range("Water friction strength",
				&movevars.waterfriction, 0.0f, 1000.0f)
			|| (print_value_usage("the speed used to calculate the ground stopping effect"), 0)
			|| !read_float_range("Minimum speed used for ground stopping", &movevars.stopspeed,
				0.0f, MAX_TEST_MOVESPEED)
			|| (print_value_usage("selecting feet, waist, or head immersion in water"), 0)
			|| !read_int_range("Water level (0=none, 1=feet, 2=waist, 3=head)", &waterlevel, 0, 3)
			|| (print_value_usage("deciding whether ground friction is applied"), 0)
			|| !read_int_range("Standing on the ground (0=no, 1=yes)", &onground,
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

		world->origin[0] = world->origin[1] = world->origin[2] = 0;
		world->mins[0] = world->mins[1] = -16;
		world->mins[2] = -24;
		world->maxs[0] = world->maxs[1] = 16;
		world->maxs[2] = 32;
		player_mins[0] = player_mins[1] = -16;
		player_mins[2] = -24;
		player_maxs[0] = player_maxs[1] = 16;
		player_maxs[2] = 32;
		start[0] = start[1] = start[2] = 0;
		end[0] = end[1] = end[2] = 0;

		print_value_usage("the center position of the obstacle in the test world");
		if (!read_vec3_range("Obstacle center position", world->origin,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the lowest x, y, and z edges of the obstacle"), 0)
			|| !read_vec3_range("Obstacle lowest corner (minimum x y z)", world->mins,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the highest x, y, and z edges of the obstacle"), 0)
			|| !read_vec3_range("Obstacle highest corner (maximum x y z)", world->maxs,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the lowest corners of the player's collision box"), 0)
			|| !read_vec3_range("Player collision lowest corner", player_mins,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the highest corners of the player's collision box"), 0)
			|| !read_vec3_range("Player collision highest corner", player_maxs,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the position where the player starts moving"), 0)
			|| !read_vec3_range("Player starting position", start,
				-MAX_TEST_POSITION, MAX_TEST_POSITION)
			|| (print_value_usage("the position the player would reach if movement is unobstructed"), 0)
			|| !read_vec3_range("Player desired ending position", end,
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
		input[0] = input[1] = input[2] = 0;
		normal[0] = normal[1] = 0;
		normal[2] = 1;
		overbounce = 1.0f;
		print_value_usage("the server-side velocity that will be reflected");
		if (!read_vec3_range("Input velocity (units per second)", input,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("describing the surface direction used for server-side reflection"), 0)
			|| !read_vec3_range("Surface normal (use -1 to 1 per axis)", normal, -1.0f, 1.0f)
			|| (print_value_usage("controlling the server-side reflection strength"), 0)
			|| !read_float_range("Overbounce (1.0 keeps speed)", &overbounce, 0.0f, 10.0f))
			goto invalid_input;

		blocked = QW_TestServerClipVelocity(input, normal, output, overbounce);
		print_clip_calculation(input, normal, overbounce, output);
		print_vec3("Output velocity", output);
		printf("Blocked flags: %d (1=floor, 2=wall/step)\n", blocked);
	}
	else if (choice == 7)
	{
		float gravity = 800.0f, frame_time = 0.013f, scale = 1.0f;
		vec3_t initial_velocity;

		pmove.velocity[0] = pmove.velocity[1] = pmove.velocity[2] = 0;
		print_value_usage("the starting velocity before gravity is applied");
		if (!read_vec3_range("Initial velocity (units per second)", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("the base downward gravity strength"), 0)
			|| !read_float_range("Gravity strength (positive pulls downward)", &gravity, 0.0f, 10000.0f)
			|| (print_value_usage("how much simulated time passes during this step"), 0)
			|| !read_float_range("Frame time (seconds)", &frame_time,
				0.0f, MAX_TEST_FRAMETIME)
			|| (print_value_usage("multiplying gravity, with negative values reversing it"), 0)
			|| !read_float_range("Gravity scale (1.0 is normal, negative reverses gravity)", &scale, -10.0f, 10.0f))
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
		float max_velocity = 2000.0f;
		vec3_t initial_velocity;
		int i;

		pmove.velocity[0] = pmove.velocity[1] = pmove.velocity[2] = 0;
		print_value_usage("the velocity whose x, y, and z components may be limited");
		if (!read_vec3_range("Initial velocity (units per second)", pmove.velocity,
				-MAX_TEST_VELOCITY, MAX_TEST_VELOCITY)
			|| (print_value_usage("the positive and negative limit for each velocity axis"), 0)
			|| !read_float_range("Maximum speed for each axis", &max_velocity,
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
	fprintf(stderr,
		"Input could not be read. Please enter only the requested numbers "
		"(use spaces between x, y, and z values).\n");
	return 1;
}
