#include "kgs.h"

static kgs_node* kgs_alloc_node(void) {
    kgs_node* node = malloc(sizeof(kgs_node));
    if (!node) {
        return 0;
    }
    memset(node, 0, sizeof(*node));
    node->grow = 1;
    node->visible = 1;
    node->background = GFX_FACE;
    node->foreground = gui_theme.text;
    node->border = gui_theme.shadow;
    node->padding = 8;
    node->gap = 8;
    node->radius = 0;
    node->direction = KGS_COLUMN;
    return node;
}

kgs_node* kgs_node_create(const char* label) {
    kgs_node* node = kgs_alloc_node();
    if (!node) {
        return 0;
    }
    if (label) {
        strncpy(node->label, label, sizeof(node->label) - 1);
        node->label[sizeof(node->label) - 1] = 0;
    }
    return node;
}

void kgs_node_add(kgs_node* parent, kgs_node* child) {
    if (!parent || !child || parent->child_count >= 12) {
        return;
    }
    child->parent = parent;
    parent->children[parent->child_count++] = child;
}

static void kgs_free_node(kgs_node* node) {
    if (!node) {
        return;
    }
    for (int i = 0; i < node->child_count; ++i) {
        kgs_free_node(node->children[i]);
    }
    if (node->image) {
        gfx_surface_destroy(node->image);
    }
    free(node);
}

kgs_scene* kgs_scene_create(int width, int height) {
    kgs_scene* scene = malloc(sizeof(kgs_scene));
    if (!scene) {
        return 0;
    }
    memset(scene, 0, sizeof(*scene));
    scene->width = width;
    scene->height = height;
    scene->background = gui_theme.face;
    scene->root = kgs_node_create("root");
    if (!scene->root) {
        free(scene);
        return 0;
    }
    scene->root->background = 0;
    scene->root->padding = 0;
    return scene;
}

void kgs_scene_destroy(kgs_scene* scene) {
    if (!scene) {
        return;
    }
    kgs_free_node(scene->root);
    free(scene);
}

int kgs_image_load(const char* path, kgs_image* image) {
    if (!path || !image) {
        return 0;
    }
    gfx_surface* surface = gfx_image_load(path);
    if (!surface) {
        return 0;
    }
    image->width = surface->width;
    image->height = surface->height;
    image->pixels = surface->pixels;
    free(surface);
    return 1;
}

void kgs_image_free(kgs_image* image) {
    if (image && image->pixels) {
        free(image->pixels);
        image->pixels = 0;
        image->width = image->height = 0;
    }
}

static void kgs_layout_node(kgs_node* node, int x, int y, int width, int height) {
    if (!node) {
        return;
    }
    node->x = x;
    node->y = y;
    node->width = width;
    node->height = height;
    if (!node->visible || node->child_count == 0) {
        return;
    }
    int horizontal = node->direction == KGS_ROW;
    int inner_x = x + node->padding;
    int inner_y = y + node->padding;
    int inner_w = width - node->padding * 2;
    int inner_h = height - node->padding * 2;
    if (inner_w < 0) {
        inner_w = 0;
    }
    if (inner_h < 0) {
        inner_h = 0;
    }
    int fixed = 0;
    int growers = 0;
    for (int i = 0; i < node->child_count; ++i) {
        kgs_node* child = node->children[i];
        if (!child->visible) {
            continue;
        }
        int size = horizontal ? child->fixed_width : child->fixed_height;
        fixed += size > 0 ? size : 0;
        if (child->grow > 0 && size <= 0) {
            ++growers;
        }
    }
    int available = (horizontal ? inner_w : inner_h) - fixed - node->gap * (node->child_count - 1);
    if (available < 0) {
        available = 0;
    }
    int share = growers ? available / growers : 0;
    int cursor = horizontal ? inner_x : inner_y;
    for (int i = 0; i < node->child_count; ++i) {
        kgs_node* child = node->children[i];
        if (!child->visible) {
            continue;
        }
        int size = horizontal ? child->fixed_width : child->fixed_height;
        if (size <= 0) {
            size = share;
        }
        int cross = horizontal ? inner_h : inner_w;
        int cross_fixed = horizontal ? child->fixed_height : child->fixed_width;
        if (cross_fixed > 0 && cross_fixed < cross) {
            cross = cross_fixed;
        }
        if (horizontal) {
            kgs_layout_node(child, cursor, inner_y, size, cross);
        } else {
            kgs_layout_node(child, inner_x, cursor, cross, size);
        }
        cursor += size + node->gap;
    }
}

void kgs_scene_layout(kgs_scene* scene) {
    if (scene && scene->root) {
        kgs_layout_node(scene->root, 0, 0, scene->width, scene->height);
    }
}

static void kgs_paint_node(
    kgs_node* node, gfx_surface* surface, int clip_x, int clip_y, int clip_w, int clip_h) {
    if (!node || !node->visible || clip_w <= 0 || clip_h <= 0) {
        return;
    }
    int left = node->x > clip_x ? node->x : clip_x;
    int top = node->y > clip_y ? node->y : clip_y;
    int right = node->x + node->width < clip_x + clip_w ? node->x + node->width : clip_x + clip_w;
    int bottom = node->y + node->height < clip_y + clip_h ? node->y + node->height : clip_y + clip_h;
    if (right <= left || bottom <= top) {
        return;
    }
    if (node->background || node->radius) {
        gfx_fill(surface, node->x, node->y, node->width, node->height, node->background);
    }
    if (node->border) {
        gfx_hline(surface, node->x, node->y, node->width, node->border);
        gfx_hline(surface, node->x, node->y + node->height - 1, node->width, node->border);
        gfx_vline(surface, node->x, node->y, node->height, node->border);
        gfx_vline(surface, node->x + node->width - 1, node->y, node->height, node->border);
    }
    if (node->label[0]) {
        gfx_text(
            surface,
            node->x + node->padding,
            node->y + node->padding,
            node->label,
            node->foreground,
            node->background);
    }
    if (node->image) {
        int padding = node->padding + (node->label[0] ? 14 : 0);
        int width = node->width - node->padding * 2;
        int height = node->height - padding - node->padding;
        if (width > 0 && height > 0) {
            if (node->image_scale) {
                gfx_blit_scale(
                    surface,
                    node->x + node->padding,
                    node->y + padding,
                    node->image,
                    0,
                    0,
                    node->image->width,
                    node->image->height,
                    width,
                    node->image->width);
            } else {
                gfx_blit(
                    surface,
                    node->x + node->padding,
                    node->y + padding,
                    node->image,
                    0,
                    0,
                    width < node->image->width ? width : node->image->width,
                    height < node->image->height ? height : node->image->height);
            }
        }
    }
    int child_clip_x = node->x > clip_x ? node->x : clip_x;
    int child_clip_y = node->y > clip_y ? node->y : clip_y;
    int child_clip_w =
        (node->x + node->width < clip_x + clip_w ? node->x + node->width : clip_x + clip_w) - child_clip_x;
    int child_clip_h =
        (node->y + node->height < clip_y + clip_h ? node->y + node->height : clip_y + clip_h) - child_clip_y;
    for (int i = 0; i < node->child_count; ++i) {
        kgs_paint_node(node->children[i], surface, child_clip_x, child_clip_y, child_clip_w, child_clip_h);
    }
}

void kgs_scene_paint(kgs_scene* scene, gfx_surface* surface) {
    if (!scene || !surface) {
        return;
    }
    if (!scene->transparent) {
        gfx_clear(surface, scene->background);
    }
    kgs_paint_node(scene->root, surface, 0, 0, surface->width, surface->height);
}

kgs_node* kgs_hit_test(kgs_scene* scene, int x, int y) {
    if (!scene || !scene->root) {
        return 0;
    }
    kgs_node* stack[64];
    int depth = 0;
    stack[depth++] = scene->root;
    while (depth > 0) {
        kgs_node* node = stack[--depth];
        int inside = x >= node->x && y >= node->y && x < node->x + node->width && y < node->y + node->height;
        if (!inside) {
            continue;
        }
        if (node->on_click) {
            return node;
        }
        for (int i = 0; i < node->child_count && depth < 64; ++i) {
            stack[depth++] = node->children[i];
        }
    }
    return 0;
}
