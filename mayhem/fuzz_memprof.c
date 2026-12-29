/*
 * Fuzz harness for the memprof PHP extension, run inside php-embed.
 *
 * The input is a byte program: each byte is an op (allocate strings/arrays of various sizes, call one of 32
 * named PHP functions to nest the frame tree, return, free). It runs under memprof (enabled by the
 * MEMPROF_PROFILE=1 trigger at request start, as a real user would), then the three dump functions are
 * called (array, callgrind, pprof). Every input gets a fresh PHP request.
 */
#include "php.h"
#include "php_main.h"
#include "zend_exceptions.h"
#include "sapi/embed/php_embed.h"
#include <stdlib.h>
#include <stdint.h>

extern zend_module_entry memprof_module_entry;

static const char prelude[] =
	"$keep = []; $keep2 = []; $i = 0; $n = strlen($d);\n"
	"function run($depth) {\n"
	"  global $d, $i, $n, $keep, $keep2;\n"
	"  while ($i < $n) {\n"
	"    $b = ord($d[$i++]); $v = $b >> 3;\n"
	"    switch ($b & 7) {\n"
	"      case 0: $keep[] = str_repeat('a', ($v + 1) * 97); break;\n"
	"      case 1: $keep[] = str_repeat('a', ($v + 1) << 12); break;\n"
	"      case 2: array_pop($keep); break;\n"
	"      case 3: if ($depth < 40) { call_user_func('f' . $v, $depth + 1); } break;\n"
	"      case 4: return;\n"
	"      case 5: $keep[] = array_fill(0, $v * 50 + 1, $depth); break;\n"
	"      case 6: for ($j = 0; $j < $v * 20; $j++) { $keep2[] = str_repeat('c', $j % 64 + 1); }\n"
	"              while (count($keep2) > 3000) { array_pop($keep2); } break;\n"
	"      case 7: $keep[] = str_repeat('b', 1 << ($v % 19)); break;\n"
	"    }\n"
	"    while (count($keep) > 48) { array_shift($keep); }\n"
	"  }\n"
	"}\n"
	"for ($k = 0; $k < 32; $k++) {\n"
	"  eval(\"function f$k(\\$dp) { global \\$keep; \\$keep[] = str_repeat('x', \" . ($k * 100 + 1) . \"); run(\\$dp); \\$keep[] = [$k]; }\");\n"
	"}\n"
	"run(0);\n";

static const char dumps[] =
	"$a = memprof_dump_array();\n"
	"$h = fopen('php://memory', 'w+'); memprof_dump_callgrind($h); fclose($h);\n"
	"$h = fopen('php://memory', 'w+'); memprof_dump_pprof($h); fclose($h);\n";

static int startup_with_memprof(sapi_module_struct *sapi_module)
{
	return php_module_startup(sapi_module, &memprof_module_entry);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	setenv("MEMPROF_PROFILE", "1", 1);
	php_embed_module.startup = startup_with_memprof;
	php_embed_module.ini_entries = strdup("display_errors=0\nlog_errors=0\nmemory_limit=256M\nhtml_errors=0\n");
	if (php_embed_init(0, NULL) == FAILURE) {
		abort();
	}
	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	/* php_embed_init() left a request active: use it, then replace it with a fresh one for the next input. */
	zend_first_try {
		zval z;
		ZVAL_STRINGL(&z, (const char *) data, size);
		zend_hash_str_update(&EG(symbol_table), "d", 1, &z);
		zend_eval_string(prelude, NULL, "fuzz-prelude");
		if (!EG(exception)) {
			zend_eval_string(dumps, NULL, "fuzz-dumps");
		}
		if (EG(exception)) {
			zend_clear_exception();
		}
	} zend_end_try();

	php_request_shutdown(NULL);
	if (php_request_startup() == FAILURE) {
		abort();
	}
	return 0;
}
