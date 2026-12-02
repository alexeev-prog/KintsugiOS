#ifndef USER_KGS_H
#define USER_KGS_H
#include "gfx.h"

/* Kintsugi Graphic System — retained scene graph foundation.
 *
 * KGS is intentionally small: a tree of boxes, a flex layout pass, a paint
 * pass and an image decoder. Widgets and the future compositor sit on top of
 * this contract instead of inventing their own geometry and clipping rules.
 * Every node owns at most twelve children; a scene is rebuilt only when the
 * application changes it, and painting is a pure function of the laid-out
 * tree, which keeps the model easy to test and extend. */

typedef struct kgs_image {
    int width, height;
    u32* pixels;
} kgs_image;

int kgs_image_load(const char* path, kgs_image* image);
void kgs_image_free(kgs_image* image);

typedef enum {
    KGS_ROW = 0,
    KGS_COLUMN
} kgs_direction;

typedef struct kgs_node kgs_node;

struct kgs_node {
    char label[64];
    int grow;
    int fixed_width, fixed_height;
    int padding;
    int gap;
    int radius;
    int visible;
    int clip;
    u32 background;
    u32 foreground;
    u32 border;
    kgs_direction direction;

    gfx_surface* image;
    int image_scale;

    int x, y, width, height;

    kgs_node* parent;
    kgs_node* children[12];
    int child_count;

    void (*on_click)(kgs_node* node, void* context);
    void* context;
};

typedef struct {
    int width, height;
    kgs_node* root;
    u32 background;
    int transparent;
} kgs_scene;

kgs_scene* kgs_scene_create(int width, int height);
void kgs_scene_destroy(kgs_scene* scene);
kgs_node* kgs_node_create(const char* label);
void kgs_node_add(kgs_node* parent, kgs_node* child);
void kgs_scene_layout(kgs_scene* scene);
void kgs_scene_paint(kgs_scene* scene, gfx_surface* surface);
kgs_node* kgs_hit_test(kgs_scene* scene, int x, int y);

#endif
