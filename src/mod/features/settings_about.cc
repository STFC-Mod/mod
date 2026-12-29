// The popup about the mod, opened by the logo button of the Mod Version row on the game's General settings page.

#include "features/settings_about.h"

#include "features/game_language.h"
#include "features/settings_dialog.h"
#include "mod.h"
#include "settings/contributors.h"
#include "settings/discord_helpers.h"

// Generated into the Zig build cache from assets/.
#include "embedded_logo_image.h"

#include <il2cpp/il2cpp.h>
#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace
{
constexpr std::string_view kAboutClose   = "close";
constexpr std::string_view kAboutDiscord = "discord";
constexpr std::string_view kAboutGitHub  = "github";

constexpr std::string_view kDiscordUrl = "https://discord.gg/PrpHgs7Vjs";
constexpr std::string_view kGitHubUrl  = "https://github.com/STFC-Mod/mod";

constexpr std::string_view kAboutStory =
    "Created by Ripper in August 2021 and passed on to netniV in February 2025, the mod is built and supported by "
    "volunteers from the community.";

// The logo on the left, the texts in a column on the right.
constexpr float kAboutMargin    = 18.0f;
constexpr float kAboutLogoWidth = 190.0f;
constexpr float kAboutLogoRatio = 828.0f / 600.0f;
constexpr float kAboutTextLeft  = kAboutLogoWidth + 34.0f;
constexpr float kAboutTextWidth = kModDialogWidth - kAboutTextLeft;

constexpr float        kAboutFont        = 20.0f;
constexpr float        kAboutHeadingFont = 18.0f;
constexpr unity::Color kAboutHeadingColor{0.36f, 0.78f, 0.95f, 1.0f};
constexpr unity::Color kAboutVersionColor{1.0f, 1.0f, 1.0f, 1.0f};

bool mod_about_open = false;

void ModAboutClick(std::string_view pressed)
{
  if (pressed == kAboutDiscord)
    unity::Application::OpenURL(kDiscordUrl);
  else if (pressed == kAboutGitHub)
    unity::Application::OpenURL(kGitHubUrl);
  else
    CloseModDialog();
}

std::string JoinNames(std::span<const std::string_view> names)
{
  std::string text;
  for (const auto name : names) {
    if (!text.empty())
      text += ", ";
    text += name;
  }
  return text;
}

// The column of texts, each below the last.
struct AboutColumn {
  unity::Transform* body;
  il2cpp::Object*   font;
  float             end = kAboutMargin;
  bool              ok  = true;

  void Add(std::string_view name, std::string_view text, float size, unity::Color color, float gap)
  {
    auto* label =
        ok ? AddDialogText(body, name, font, size, {kAboutTextWidth, size}, {}, unity::TMP_Text::Alignment::TopLeft)
           : nullptr;
    auto* rect = label ? label->gameObject()->GetComponent<unity::RectTransform>() : nullptr;
    if (!rect) {
      ok = false;
      return;
    }
    label->SetColor(color);
    label->SetText(text);
    const float height = std::max(size, label->GetPreferredValues(kAboutTextWidth, 10000.0f).y);
    rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.0f, 1.0f}, {kAboutTextWidth, height},
                {kAboutTextLeft - kModDialogWidth * 0.5f, -end});
    end += height + gap;
  }

  void AddPeople(std::string_view heading, std::span<const std::string_view> names, float gap)
  {
    Add("Heading", heading, kAboutHeadingFont, kAboutHeadingColor, 3.0f);
    Add("Names", JoinNames(names), kAboutFont, kDialogTextColor, gap);
  }
};

// Level with the middle of the texts.
bool AddAboutLogo(unity::Transform* body, float height)
{
  auto* sprite = ModLogoSprite();
  // The texts do without it.
  if (!sprite)
    return true;
  auto* object = AddDialogPart(body, "Logo", {kAboutLogoWidth, kAboutLogoWidth * kAboutLogoRatio},
                               {(kAboutLogoWidth - kModDialogWidth) * 0.5f, -height * 0.5f});
  auto* image  = AddDialogImage(object, {1.0f, 1.0f, 1.0f, 1.0f});
  if (!image)
    return false;
  image->SetSprite(sprite);
  image->SetPreserveAspect(true);
  image->SetRaycastTarget(false);
  return true;
}

bool BuildModAbout(unity::Transform* body, il2cpp::Object* font)
{
  AboutColumn column{body, font};
  column.Add("Version", Translate("Version {{version}}", {{"version", ModVersion()}}), kAboutFont, kAboutVersionColor,
             8.0f);
  column.Add("Story", Translate(kAboutStory), kAboutFont, kDialogTextColor, 16.0f);
  column.AddPeople(Translate("DISCORD HELPERS"), mod_settings::kDiscordHelpers, 16.0f);
  column.AddPeople(Translate("CONTRIBUTORS"), mod_settings::kContributors, kAboutMargin);
  const float height = std::max(column.end, kAboutLogoWidth * kAboutLogoRatio + 2.0f * kAboutMargin);
  SetModDialogHeight(height);
  return column.ok && AddAboutLogo(body, height);
}
} // namespace

unity::Sprite* ModLogoSprite()
{
  // Never destroyed: its GC handles must not be released after the runtime has shut down.
  static auto& logo = *new unity::ImageAsset;
  return logo.Load(g_embeddedLogoImage, g_embeddedLogoImage_SIZE, true) ? logo.Sprite() : nullptr;
}

bool OpenModAbout(unity::Component* row)
{
  ModDialog dialog{.title = "STFC Community Mod"};
  dialog.build   = BuildModAbout;
  dialog.click   = ModAboutClick;
  dialog.closed  = [] { mod_about_open = false; };
  dialog.buttons = {{std::string(kAboutDiscord), "DISCORD", true},
                    {std::string(kAboutGitHub), "GITHUB", true},
                    {std::string(kAboutClose), GameText("shared_close_caps", "shared_common", "CLOSE")}};
  // Another popup being open leaves this as it is.
  if (!OpenModDialog(row, std::move(dialog)))
    return false;
  return mod_about_open = true;
}

void ModAboutFrame()
{
  if (mod_about_open && unity::Application::isFocused() && ModDialogReady() && unity::Key::Down(unity::KeyCode::Escape))
    CloseModDialog();
}
