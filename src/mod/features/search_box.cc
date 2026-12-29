// The search box the mod builds for its own filters: those of search_boxes.cc and the Mod Settings page.
#include "features/search_box.h"

#include "translations.h"

namespace
{
// A stretched child of `parent` with `inset` on every side. Inactive until the caller is done with it.
unity::RectTransform* AddSearchPart(unity::RectTransform* parent, std::string_view name, float inset,
                                    il2cpp::GcHandle& object)
{
  auto* rect = unity::CreateUiObject(name, parent, object);
  if (rect)
    rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {-2.0f * inset, -2.0f * inset}, {0.0f, 0.0f});
  return rect;
}

unity::TMP_Text* AddSearchText(unity::RectTransform* area, std::string_view name, unity::TMP_Text* font_source,
                               unity::Color color, il2cpp::GcHandle& object)
{
  auto* rect = AddSearchPart(area, name, 0.0f, object);
  auto* text = rect ? object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font_source->font());
  text->SetFontSize(font_source->fontSize());
  text->SetColor(color);
  text->SetAlignment(unity::TMP_Text::Alignment::Left);
  text->SetEnableWordWrapping(false);
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  return text;
}
} // namespace

unity::RectTransform* SearchRectOf(il2cpp::Object* component)
{
  auto* as_component = component->As<unity::Component>();
  auto* transform    = as_component ? as_component->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

unity::TMP_Text* SearchFontSource(unity::Transform* transform)
{
  for (int32_t depth = 0; transform && depth < 8; ++depth, transform = transform->parent())
    if (auto* object = transform->gameObject())
      if (auto* text = object->GetComponentInChildren<unity::TextMeshProUGUI>(); text && text->font())
        return text;
  return nullptr;
}

unity::TMP_InputField* CreateSearchBox(unity::RectTransform* parent, const char*& failure)
{
  auto* font_source = SearchFontSource(parent);
  if (!font_source) {
    failure = "no text nearby to take a font from";
    return nullptr;
  }
  failure = "a Unity UI class is missing";
  // Only the root is kept; the hierarchy owns the parts once they are parented.
  il2cpp::GcHandle root, fill, area, text_object, placeholder_object;
  auto*            root_rect = unity::CreateUiObject("CommunityMod_SearchBox", parent, root);
  auto*            object    = root.Get<unity::GameObject>();
  auto*            frame     = root_rect ? object->AddComponent<unity::Image>() : nullptr;
  if (!frame)
    return nullptr;
  frame->SetColor({0.45f, 0.5f, 0.55f, 1.0f});
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);

  auto* fill_rect  = AddSearchPart(root_rect, "Fill", 1.5f, fill);
  auto* fill_image = fill_rect ? fill.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!fill_image)
    return nullptr;
  fill_image->SetColor({0.04f, 0.07f, 0.1f, 1.0f});
  fill_image->SetRaycastTarget(false);

  auto* area_rect = AddSearchPart(root_rect, "Text Area", 8.0f, area);
  if (!area_rect || !area.Get<unity::GameObject>()->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* placeholder =
      AddSearchText(area_rect, "Placeholder", font_source, {0.55f, 0.6f, 0.65f, 1.0f}, placeholder_object);
  auto* text = AddSearchText(area_rect, "Text", font_source, {0.92f, 0.94f, 0.96f, 1.0f}, text_object);
  if (!placeholder || !text)
    return nullptr;
  placeholder->SetText(Translate("Search"));

  auto* input = object->AddComponent<unity::TMP_InputField>();
  if (!input)
    return nullptr;
  input->SetTargetGraphic(frame);
  input->SetTextViewport(area_rect);
  input->SetTextComponent(text);
  input->SetPlaceholder(placeholder);
  input->SetFontAsset(font_source->font());
  input->SetPointSize(font_source->fontSize());
  input->SetCaretColor({0.92f, 0.94f, 0.96f, 1.0f});
  for (auto* part : {&fill, &area, &placeholder_object, &text_object})
    part->Get<unity::GameObject>()->SetActive(true);
  object->SetActive(true);
  failure = nullptr;
  return input;
}

void ActivateModSearchBox(unity::TMP_InputField* box)
{
  if (auto* events = unity::EventSystem::current())
    events->SetSelectedGameObject(box->gameObject());
  box->ActivateInputField();
}
