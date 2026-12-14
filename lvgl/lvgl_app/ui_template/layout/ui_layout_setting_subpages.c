#include "ui_layout_setting_subpages.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    ui_layout_page_t page;
    size_t index;
} setting_card_row_t;

static ui_layout_page_t *s_owner;
static ui_layout_page_t s_subpage;
static ui_layout_page_t s_add_page;
static setting_card_row_t *s_rows;
static size_t s_row_count;
static char **s_cards;
static size_t s_card_count;
static char s_password[5];

static bool setting_subpage_show(const char *name);

static lv_obj_t *setting_subpage_widget(const char *bind)
{
    if (s_subpage.root == NULL)
        return NULL;
    return ui_layout_page_bind_widget(s_subpage.name, bind);
}

static void setting_card_action(void *user, const char *page, const char *action,
                                lv_event_code_t event, lv_obj_t *widget)
{
    const setting_card_row_t *row = user;
    (void)page;
    (void)event;
    (void)widget;
    if (row == NULL || row->index >= s_card_count)
        return;
    LV_LOG_USER("setting action=%s card=%u pending service", action, (unsigned)row->index);
}

static void setting_rows_close(void)
{
    for (size_t index = 0; index < s_row_count; index++) {
        ui_layout_page_action_unregister(s_rows[index].page.name, "nfc_card_select");
        ui_layout_page_action_unregister(s_rows[index].page.name, "nfc_card_delete");
        ui_layout_page_close(&s_rows[index].page);
    }
    lv_free(s_rows);
    s_rows = NULL;
    s_row_count = 0;
    ui_layout_page_action_unregister("setting_nfc_add", "nfc_add");
    ui_layout_page_close(&s_add_page);
}

static void setting_password_refresh(void)
{
    size_t length = strlen(s_password);
    for (size_t index = 0; index < 4; index++) {
        char bind[48];
        char digit[2] = {0};
        (void)snprintf(bind, sizeof(bind), "setting.password.digit.%u", (unsigned)index);
        lv_obj_t *label = setting_subpage_widget(bind);
        if (index < length)
            digit[0] = s_password[index];
        if (label != NULL)
            (void)ui_layout_set_label_text(s_subpage.layout, bind, digit);
    }
}

static void setting_subpage_action(void *user, const char *page, const char *action,
                                   lv_event_code_t event, lv_obj_t *widget)
{
    (void)user;
    (void)page;
    (void)event;
    (void)widget;
    if (strcmp(action, "subpage_parent") == 0) {
        ui_layout_setting_subpages_close();
    } else if (strcmp(action, "subpage_cards") == 0) {
        (void)setting_subpage_show("setting_nfc_cards");
    } else if (strcmp(action, "nfc_add") == 0) {
        if (setting_subpage_show("setting_nfc_learning")) {
            LV_LOG_USER("setting action=nfc_learn pending service");
        }
    } else if (strcmp(action, "password_confirm") == 0) {
        LV_LOG_USER("setting action=password_confirm length=%u pending service",
                    (unsigned)strlen(s_password));
    } else if (strncmp(action, "password_", 9) == 0) {
        const char *key = action + 9;
        size_t length = strlen(s_password);
        if (strcmp(key, "back") == 0) {
            if (length > 0)
                s_password[length - 1] = '\0';
        } else if (strcmp(key, "del") == 0) {
            memset(s_password, 0, sizeof(s_password));
        } else if (length < sizeof(s_password) - 1) {
            s_password[length] = strcmp(key, "hash") == 0   ? '#'
                                 : strcmp(key, "star") == 0 ? '*'
                                                            : key[0];
            s_password[length + 1] = '\0';
        }
        lv_obj_t *notice = setting_subpage_widget("setting.password.notice");
        if (notice != NULL)
            lv_obj_set_hidden(notice, true);
        setting_password_refresh();
    }
}

static const char *s_subpage_actions[] = {
    "subpage_parent", "subpage_cards",   "password_0",    "password_1",    "password_2",
    "password_3",     "password_4",      "password_5",    "password_6",    "password_7",
    "password_8",     "password_9",      "password_hash", "password_star", "password_back",
    "password_del",   "password_confirm"};

static void setting_subpage_destroy(void)
{
    setting_rows_close();
    if (s_subpage.root != NULL) {
        for (size_t index = 0; index < sizeof(s_subpage_actions) / sizeof(s_subpage_actions[0]);
             index++) {
            ui_layout_page_action_unregister(s_subpage.name, s_subpage_actions[index]);
        }
        ui_layout_page_close(&s_subpage);
    }
}

static int setting_rows_create(void)
{
    lv_obj_t *list = setting_subpage_widget("setting.nfc.cards");
    if (list == NULL)
        return -1;
    if (s_card_count > SIZE_MAX / sizeof(*s_rows))
        return -1;
    if (s_card_count > 0) {
        s_rows = lv_malloc_zeroed(s_card_count * sizeof(*s_rows));
        if (s_rows == NULL)
            return -1;
    }
    for (size_t index = 0; index < s_card_count; index++) {
        char instance[32];
        setting_card_row_t *row = &s_rows[index];
        int length = snprintf(instance, sizeof(instance), "setting_nfc_card_%u", (unsigned)index);
        if (length < 0 || (size_t)length >= sizeof(instance))
            goto failed;
        row->index = index;
        if (ui_layout_page_action_register(instance, "nfc_card_select", setting_card_action, row) !=
                0 ||
            ui_layout_page_action_register(instance, "nfc_card_delete", setting_card_action, row) !=
                0 ||
            ui_layout_page_create_fragment_in(
                &row->page, "setting_nfc", "setting.fragment.nfc_card", instance, list) == NULL) {
            ui_layout_page_action_unregister(instance, "nfc_card_select");
            ui_layout_page_action_unregister(instance, "nfc_card_delete");
            goto failed;
        }
        s_row_count++;
        lv_obj_t *label = ui_layout_page_bind_widget(instance, "setting.nfc.card.label");
        if (label == NULL)
            goto failed;
        (void)ui_layout_set_label_text(row->page.layout, "setting.nfc.card.label", s_cards[index]);
    }
    if (ui_layout_page_action_register("setting_nfc_add", "nfc_add", setting_subpage_action,
                                       NULL) != 0 ||
        ui_layout_page_create_fragment_in(&s_add_page, "setting_nfc", "setting.fragment.nfc_add",
                                          "setting_nfc_add", list) == NULL)
        goto failed;
    lv_obj_update_layout(list);
    return 0;
failed:
    setting_rows_close();
    return -1;
}

void ui_layout_setting_subpages_close(void)
{
    setting_subpage_destroy();
    if (s_owner != NULL && s_owner->root != NULL) {
        lv_obj_t *primary = ui_layout_page_bind_widget(s_owner->name, "setting.primary");
        lv_obj_t *host = ui_layout_page_bind_widget(s_owner->name, "setting.subpage.host");
        if (primary != NULL)
            lv_obj_set_hidden(primary, false);
        if (host != NULL)
            lv_obj_set_hidden(host, true);
    }
    s_owner = NULL;
    memset(s_password, 0, sizeof(s_password));
}

static void setting_subpage_images_fit(lv_obj_t *root)
{
    if (lv_obj_check_type(root, &lv_image_class))
        lv_image_set_inner_align(root, LV_IMAGE_ALIGN_STRETCH);
    for (uint32_t index = 0; index < lv_obj_get_child_count(root); index++) {
        setting_subpage_images_fit(lv_obj_get_child(root, index));
    }
}

static bool setting_subpage_show(const char *name)
{
    lv_obj_t *host;
    lv_obj_t *primary;
    if (s_owner == NULL || s_owner->root == NULL)
        return false;
    host = ui_layout_page_bind_widget(s_owner->name, "setting.subpage.host");
    primary = ui_layout_page_bind_widget(s_owner->name, "setting.primary");
    if (host == NULL || primary == NULL)
        return false;
    setting_subpage_destroy();
    for (size_t index = 0; index < sizeof(s_subpage_actions) / sizeof(s_subpage_actions[0]);
         index++) {
        if (ui_layout_page_action_register(name, s_subpage_actions[index], setting_subpage_action,
                                           NULL) != 0) {
            for (size_t previous = 0; previous < index; previous++) {
                ui_layout_page_action_unregister(name, s_subpage_actions[previous]);
            }
            ui_layout_setting_subpages_close();
            return false;
        }
    }
    char fragment[64];
    (void)snprintf(fragment, sizeof(fragment), "setting.fragment.%s", name + 8);
    const char *source =
        strncmp(name, "setting_password", 16) == 0 ? "setting_password" : "setting_nfc";
    if (ui_layout_page_create_fragment_in(&s_subpage, source, fragment, name, host) == NULL) {
        for (size_t index = 0; index < sizeof(s_subpage_actions) / sizeof(s_subpage_actions[0]);
             index++) {
            ui_layout_page_action_unregister(name, s_subpage_actions[index]);
        }
        ui_layout_setting_subpages_close();
        return false;
    }
    if (strcmp(name, "setting_nfc_cards") == 0 && setting_rows_create() != 0) {
        ui_layout_setting_subpages_close();
        return false;
    }
    setting_subpage_images_fit(s_subpage.root);
    lv_obj_set_hidden(primary, true);
    lv_obj_set_hidden(host, false);
    setting_password_refresh();
    return true;
}

bool ui_layout_setting_subpage_open(ui_layout_page_t *owner, const char *action)
{
    ui_layout_setting_subpages_close();
    s_owner = owner;
    if (strcmp(action, "password_set") == 0)
        return setting_subpage_show("setting_password_input");
    if (strcmp(action, "nfc_learn") == 0) {
        bool opened = setting_subpage_show("setting_nfc_learning");
        if (opened)
            LV_LOG_USER("setting action=nfc_learn pending service");
        return opened;
    }
    return setting_subpage_show("setting_nfc_cards");
}

static void setting_cards_free(char **cards, size_t count)
{
    for (size_t index = 0; index < count; index++)
        lv_free(cards[index]);
    lv_free(cards);
}

void ui_layout_setting_subpages_reset(void)
{
    ui_layout_setting_subpages_close();
    setting_cards_free(s_cards, s_card_count);
    s_cards = NULL;
    s_card_count = 0;
}
