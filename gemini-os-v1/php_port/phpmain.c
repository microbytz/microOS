/* phpmain.c - PHP.ELF driver: real PHP 8.4 Zend engine on Gemini OS.
 *
 * Uses the embed SAPI (sapi/embed/php_embed.c). Modes:
 *   no args / -t : boot self-test (eval'd PHP snippets, serial markers)
 *   -r 'code'    : eval code string
 *   file.php     : execute script file (must contain <?php tags)
 */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* embed SAPI entry points */
extern int php_embed_init(int argc, char **argv);
extern void php_embed_shutdown(void);

/* Zend API */
#include "zend_execute.h"
#include "zend_compile.h"
#include "zend_globals.h"
#include "zend_stream.h"

static int run_string(const char *code, const char *name) {
    /* retval_ptr MUST be NULL: non-NULL wraps the source as "return <code>;"
       which turns every statement snippet into a parse error. */
    zend_result rc = zend_eval_string(code, NULL, name);
    return rc == SUCCESS ? 0 : 1;
}

int main(int argc, char **argv) {
    if (php_embed_init(argc, argv) == FAILURE) {
        fprintf(stderr, "php: embed init failed\n");
        return 1;
    }

    int rc = 0;

    if (argc > 1 && strcmp(argv[1], "-r") == 0 && argc > 2) {
        /* eval a code string */
        rc = run_string(argv[2], "command line code");
    } else if (argc > 1 && argv[1][0] != '-') {
        /* run a script file */
        zend_file_handle file_handle;
        zend_stream_init_filename(&file_handle, argv[1]);
        zend_result r = zend_execute_scripts(ZEND_REQUIRE, NULL, 1, &file_handle);
        zend_destroy_file_handle(&file_handle);
        rc = (r == SUCCESS) ? 0 : 1;
    } else {
        /* boot self-test: granular eval steps so failures isolate */
        printf("PHP: boot test\n");
        fflush(stdout);

#define PHPT(code, tag) do { \
        int r_ = run_string(code, "phptest"); \
        printf("PHP: step %s rc=%d\n", tag, r_); \
        fflush(stdout); \
    } while (0)

        PHPT("echo \"PHP: echo ok\\n\";", "echo");
        PHPT("echo \"PHP: arith \", 6*7, \" fib \", fib(20), \"\\n\";\n"
             "function fib($n){ return $n<2 ? $n : fib($n-1)+fib($n-2); }", "fib");
        PHPT("echo \"PHP: str \", strtoupper('hello'), ' ', strlen('world'), \"\\n\";", "str");
        PHPT("$a=[3,1,2]; sort($a); echo \"PHP: sort \", implode(',', $a), \"\\n\";", "sort");
        PHPT("echo \"PHP: json \", json_encode(['a'=>1,'b'=>[2,3]]), \"\\n\";", "json");
        PHPT("echo \"PHP: math \", intdiv(17,5), ' ', 17%5, ' ', sqrt(16), \"\\n\";", "math");
        PHPT("try { throw new Exception('boom'); } catch (Exception $e) { echo \"PHP: exc \", $e->getMessage(), \"\\n\"; }", "exc");
        PHPT("class Dog { function speak() { return 'woof'; } }\n"
             "echo \"PHP: class \", (new Dog)->speak(), \"\\n\";", "class");
        /* array-key forensics: is_list probes for the json_encode bug */
        PHPT("echo \"PHP: list \", json_encode([5,6,7]), \"\\n\";", "list");
        PHPT("echo \"PHP: keys \", json_encode(array_keys([5,6,7])), \"\\n\";", "keys");
        PHPT("var_dump([5,6,7]);", "vd");
        PHPT("echo \"PHP: done\\n\";", "done");
#undef PHPT
    }

    php_embed_shutdown();
    return rc;
}
