#include "rexx.h"
#include <string.h>

#include "console.h"

static int eval_int(Context* ctx, AST* node);

static void kprint_token(const char* s, size_t len)
{
    for (size_t i = 0; i < len; i++)
        kputc(s[i]);
    kputc('\n');
}

static int katoi(const char* s)
{
    int result = 0;
    int sign = 1;

    if (*s == '-') {
        sign = -1;
        s++;
    }

    while (*s >= '0' && *s <= '9') {
        result = result * 10 + (*s - '0');
        s++;
    }

    return result * sign;
}

static void kernel_halt(void)
{
    while (1) {
        __asm__ volatile("wfe");
    }
}


/* An expression's value as text: a literal as written, a variable's
 * value, anything else worked out as a number. */
static void eval_text(Context* ctx, AST* node, char* out, size_t size)
{
    out[0] = 0;
    if (!node || size < 12) return;
    if (node->type == AST_STRING || node->type == AST_NUMBER) {
        size_t n = node->length < size - 1 ? node->length : size - 1;
        memcpy(out, node->value, n);
        out[n] = 0;
    } else if (node->type == AST_VAR) {
        char name[32];
        copy_name(name, node->value, node->length);
        strncpy(out, runtime_get(ctx, name), size - 1);
        out[size - 1] = 0;
    } else {
        int v = eval_int(ctx, node);
        char tmp[12];
        int i = 0, j = 0;
        unsigned u = v < 0 ? 0u - (unsigned)v : (unsigned)v;
        do tmp[i++] = (char)('0' + u % 10); while (u /= 10);
        if (v < 0) out[j++] = '-';
        while (i) out[j++] = tmp[--i];
        out[j] = 0;
    }
}

/* An IF condition: numbers, variables, + - * / and > < = (1 or 0). */
static int eval_int(Context* ctx, AST* node)
{
    if (!node) return 0;
    switch (node->type) {
    case AST_NUMBER:
        return katoi(node->value);      /* (stops at the token's end) */
    case AST_VAR: {
        char name[32];
        copy_name(name, node->value, node->length);
        const char* v = runtime_get(ctx, name);
        return v ? katoi(v) : 0;
    }
    case AST_ADD: {
        int a = eval_int(ctx, node->left);
        int b = eval_int(ctx, node->right);
        switch (node->op) {
        case TOK_PLUS:  return a + b;
        case TOK_MINUS: return a - b;
        case TOK_MUL:   return a * b;
        case TOK_DIV:   return b ? a / b : 0;
        case TOK_GT:    return a > b;
        case TOK_LT:    return a < b;
        case TOK_EQ:    return a == b;
        default:        return 0;
        }
    }
    default:
        return 0;
    }
}

void eval(Context* ctx, AST* node)
{
    if (!node) return;

    switch (node->type) {

    case AST_SAY: {
        char text[128];
        eval_text(ctx, node->left, text, sizeof text);
        kprint_token(text, strlen(text));
        break;
    }

    case AST_ASSIGN: {
        char name[32], value[128];
        copy_name(name, node->left->value, node->left->length);
        eval_text(ctx, node->right, value, sizeof value);
        runtime_set(ctx, name, value);
        break;
    }

    case AST_EXIT:
        kernel_halt();

    case AST_IF: {
            int cond = eval_int(ctx, node->left);

            if (cond) {
                eval(ctx, node->right);
            } else if (node->third) {
                eval(ctx, node->third);
            }

            return;
    }
    case AST_BLOCK: {
            AST* stmt = node->left;
            while (stmt) {
                eval(ctx, stmt);
                stmt = stmt->next;
            }
            return;
    }

    case AST_PROC:
        if (ctx->proc_count < MAX_PROCS) {
            Procedure* p = &ctx->procs[ctx->proc_count++];
            copy_name(p->name, node->value, node->length);
            p->body = node->left;
        }
        return;

    case AST_CALL:
        {
            for (size_t i = 0; i < ctx->builtin_count; i++) {
                if (names_equal(ctx->builtins[i].name, node->value)) {
                    ctx->builtins[i].fn(ctx, node->left);
                    return;
                }
            }

            /* user procedure fallback */
        }
    default:
        break;
    }
}
