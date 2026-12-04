#ifndef ISKRA_AST_H
#define ISKRA_AST_H

#include "value.h"
#include "lexer.h"

typedef enum {
    N_NIL, N_BOOL, N_INT, N_FLOAT, N_STRING, N_FSTRING, N_VAR,
    N_BINARY, N_UNARY, N_CALL, N_INDEX, N_ATTR, N_LIST, N_MAP,
    N_ASSIGN, N_LET, N_IF, N_WHILE, N_FOR, N_FN, N_RETURN,
    N_BREAK, N_CONTINUE, N_BLOCK, N_EXPR, N_PASS, N_IMPORT
} NodeType;

typedef struct Node Node;

struct Node {
    NodeType type;
    int line;
    union {
        struct { Value value; } literal;
        struct { ObjString* name; } var;
        struct { Node* left; TokenType op; Node* right; } binary;
        struct { TokenType op; Node* operand; } unary;
        struct { Node* callee; Node** args; int argc; } call;
        struct { Node* object; Node* index; } index;
        struct { Node* object; ObjString* name; } attr;
        struct { Node** items; int count; } list;
        struct { Node** keys; Node** values; int count; } map;
        struct { Node* target; TokenType op; Node* value; } assign;
        struct { ObjString* name; Node* value; } let;
        struct { Node* cond; Node* then_branch; Node* else_branch; } ifelse;
        struct { Node* cond; Node* body; } whileloop;
        struct { ObjString* var; Node* iterable; Node* body; } forloop;
        struct { ObjString* name; ObjString** params; int arity; Node* body; } fn;
        struct { Node* value; } ret;
        struct { Node** stmts; int count; } block;
        struct { Node** stmts; int count; } import;
        struct { Node* expr; } expr_stmt;
        struct { Node** parts; bool* is_expr; int count; } fstring;
    } as;
};

Node* isk_node_new(NodeType type, int line);
void isk_node_free(Node* node);

#endif
