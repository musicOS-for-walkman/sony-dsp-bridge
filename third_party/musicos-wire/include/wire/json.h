/* Public facade: include <wire/json.h> with -Iwire/include.
 *
 * The canonical implementation header stays at player/wire/json.h so every
 * existing "wire/json.h" include (which resolves through -I.) keeps working.
 * libmusicos_frontend.a compiles with -Iwire/include only and never relies on
 * -I. being on the command line (ADR-0100 D1/A11).
 */
#include "../../json.h"
