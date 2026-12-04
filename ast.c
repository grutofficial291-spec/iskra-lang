#include "ast.h"
#include <stdlib.h>

Node* isk_node_new(NodeType type, int line) {
    Node* node = (Node*)calloc(1, sizeof(Node));
    if (!node) { fprintf(stderr, "iskra: out of memory\n"); exit(70); }
    node->type = type;
    node->line = line;
    return node;
}

void isk_node_free(Node* node) {
    if (!node) return;
    switch (node->type) {
        case N_BINARY: isk_node_free(node->as.binary.left); isk_node_free(node->as.binary.right); break;
        case N_UNARY: isk_node_free(node->as.unary.operand); break;
        case N_CALL:
            isk_node_free(node->as.call.callee);
            for (int i = 0; i < node->as.call.argc; i++) isk_node_free(node->as.call.args[i]);
            free(node->as.call.args);
            break;
        case N_INDEX: isk_node_free(node->as.index.object); isk_node_free(node->as.index.index); break;
        case N_ATTR: isk_node_free(node->as.attr.object); break;
        case N_LIST:
            for (int i = 0; i < node->as.list.count; i++) isk_node_free(node->as.list.items[i]);
            free(node->as.list.items);
            break;
        case N_MAP:
            for (int i = 0; i < node->as.map.count; i++) {
                isk_node_free(node->as.map.keys[i]);
                isk_node_free(node->as.map.values[i]);
            }
            free(node->as.map.keys);
            free(node->as.map.values);
            break;
        case N_ASSIGN: isk_node_free(node->as.assign.target); isk_node_free(node->as.assign.value); break;
        case N_LET: isk_node_free(node->as.let.value); break;
        case N_IF:
            isk_node_free(node->as.ifelse.cond);
            isk_node_free(node->as.ifelse.then_branch);
            isk_node_free(node->as.ifelse.else_branch);
            break;
        case N_WHILE: isk_node_free(node->as.whileloop.cond); isk_node_free(node->as.whileloop.body); break;
        case N_FOR: isk_node_free(node->as.forloop.iterable); isk_node_free(node->as.forloop.body); break;
        case N_FN:
            free(node->as.fn.params);
            isk_node_free(node->as.fn.body);
            break;
        case N_RETURN: isk_node_free(node->as.ret.value); break;
        case N_BLOCK:
            for (int i = 0; i < node->as.block.count; i++) isk_node_free(node->as.block.stmts[i]);
            free(node->as.block.stmts);
            break;
        case N_IMPORT:
            for (int i = 0; i < node->as.import.count; i++) isk_node_free(node->as.import.stmts[i]);
            free(node->as.import.stmts);
            break;
        case N_EXPR: isk_node_free(node->as.expr_stmt.expr); break;
        case N_FSTRING:
            for (int i = 0; i < node->as.fstring.count; i++) isk_node_free(node->as.fstring.parts[i]);
            free(node->as.fstring.parts);
            free(node->as.fstring.is_expr);
            break;
        default: break;
    }
    free(node);
}
