// This file is part of Projecteur - https://github.com/jahnf/projecteur
// - See LICENSE.md and README.md

#include "settings.h"

#include "device.h"
#include "deviceinput.h"
#include "projecteur_settings_debug.h"
#include "projecteurconfig.h"
#include <kconfig_version.h>

#include <algorithm>
#include <utility>

#include <KConfig>
#include <KConfigGroup>
#include <KLocalizedString>

#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QPalette>
#include <QQmlPropertyMap>

namespace {
  QQmlPropertyMap* createQmlPropertyMap(QObject* parent)
  {
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    return QQmlPropertyMap::create(parent);
#else
    return new QQmlPropertyMap(parent);
#endif
  }

  // -----------------------------------------------------------------------------------------------
  namespace settings {
    constexpr char showSpotShade[] = "showSpotShade";
    constexpr char spotSize[] = "spotSize";
    constexpr char showCenterDot[] = "showCenterDot";
    constexpr char dotSize[] = "dotSize";
    constexpr char dotColor[] = "dotColor";
    constexpr char dotOpacity[] = "dotOpacity";
    constexpr char dotMode[] = "dotMode";
    constexpr char dotTrailEnabled[] = "dotTrailEnabled";
    constexpr char shadeColor[] = "shadeColor";
    constexpr char shadeOpacity[] = "shadeOpacity";
    constexpr char cursor[] = "cursor";
    constexpr char spotShape[] = "spotShape";
    constexpr char spotRotation[] ="spotRotation";
    constexpr char showBorder[] = "showBorder";
    constexpr char borderColor[] ="borderColor";
    constexpr char borderSize[] = "borderSize";
    constexpr char borderOpacity[] = "borderOpacity";
    constexpr char zoomEnabled[] = "enableZoom";
    constexpr char zoomFactor[] = "zoomFactor";
    constexpr char zoomMode[] = "zoomMode";
    constexpr char multiScreenOverlay[] = "multiScreenOverlay";
    constexpr char presentationTimerEnabled[] = "presentationTimerEnabled";
    constexpr char presentationTimerDurationSeconds[] = "presentationTimerDurationSeconds";

    // -- device specific
    constexpr char inputSequenceInterval[] = "inputSequenceInterval";
    constexpr char presentationTimerHapticStrength[] = "presentationTimerHapticStrength";

    namespace defaultValue {
      constexpr bool showSpotShade = true;
      constexpr int spotSize = 32;
      constexpr bool showCenterDot = false;
      constexpr int dotSize = 5;
      constexpr auto dotColor = Qt::red;
      constexpr double dotOpacity = 0.8;
      constexpr char dotMode[] = "solid";
      constexpr bool dotTrailEnabled = false;
      constexpr char shadeColor[] = "#222222";
      constexpr double shadeOpacity = 0.3;
      constexpr Qt::CursorShape cursor = Qt::BlankCursor;
      constexpr char spotShape[] = "spotshapes/Circle.qml";
      constexpr double spotRotation = 0.0;
      constexpr bool showBorder = true;
      constexpr auto borderColor = "#73d216"; // some kind of neon-like-green
      constexpr int borderSize = 4;
      constexpr double borderOpacity = 0.8;
      constexpr bool zoomEnabled = false;
      constexpr double zoomFactor = 2.0;
      constexpr char zoomMode[] = "smooth";
      constexpr bool multiScreenOverlay = false;
      constexpr bool presentationTimerEnabled = false;
      constexpr int presentationTimerDurationSeconds = 15 * 60;

      // -- device specific defaults
      constexpr int inputSequenceInterval = 250;
      constexpr int presentationTimerHapticStrength = 50;
    } // end namespace defaultValue

    namespace ranges {
      constexpr Settings::SettingRange<int> spotSize{ 5, 100 };
      constexpr Settings::SettingRange<int> dotSize{ 3, 100 };
      constexpr Settings::SettingRange<double> dotOpacity{ 0.0, 1.0 };
      constexpr Settings::SettingRange<double> shadeOpacity{ 0.0, 1.0 };
      constexpr Settings::SettingRange<double> spotRotation{ 0.0, 360.0 };
      constexpr Settings::SettingRange<int> borderSize{ 0, 100 };
      constexpr Settings::SettingRange<double> borderOpacity{ 0.0, 1.0 };
      constexpr Settings::SettingRange<double> zoomFactor{ 1.5, 20.0 };

      constexpr Settings::SettingRange<int> inputSequenceInterval{ 100, 950 };
    } // end namespace ranges
  } // end namespace settings

  // -----------------------------------------------------------------------------------------------
  bool toBool(const QString& value) {
    return (value.toLower() == "true" || value.toLower() == "on" || value.toInt() > 0);
  }

  // -----------------------------------------------------------------------------------------------
  bool isZoomMode(const QString& mode) {
    return mode == QStringLiteral("smooth")
        || mode == QStringLiteral("text")
        || mode == QStringLiteral("pixel");
  }

  bool isDotMode(const QString& mode) {
    return mode == QStringLiteral("solid")
        || mode == QStringLiteral("diffuse");
  }

  // -----------------------------------------------------------------------------------------------
  #define SETTINGS_PRESET_PREFIX "Preset_"
  QString presetSection(const QString& preset, bool withSeparator = true) {
     return QString(SETTINGS_PRESET_PREFIX "%1%2").arg(preset).arg(withSeparator ? "/" : "");
  }

  // -----------------------------------------------------------------------------------------------
  QString settingsKey(const DeviceId& dId, const QString& key) {
    return QString("Device_%1_%2/%3")
      .arg(formatHexId(dId.vendorId), formatHexId(dId.productId), key);
  }

  struct ConfigEntry {
    KConfigGroup group;
    QString key;
  };

  ConfigEntry configEntry(KConfig* config, const QString& path)
  {
    auto parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() == 1) {
      return {KConfigGroup(config, QStringLiteral("General")), parts.constFirst()};
    }

    KConfigGroup group(config, parts.takeFirst());
    while (parts.size() > 1) {
      group = group.group(parts.takeFirst());
    }
    return {group, parts.constFirst()};
  }

  void writeConfigValue(KConfig* config, const QString& path, const QVariant& value)
  {
    auto entry = configEntry(config, path);
    if (value.metaType().id() == QMetaType::QByteArray) {
      entry.group.writeEntry(entry.key, value.toByteArray());
    } else {
      entry.group.writeEntry(entry.key, value);
    }
  }

  constexpr quint32 inputMapFormatVersion = 1;
  constexpr auto inputMapConfigDataKey = "inputMapConfigData";

  std::unique_ptr<KConfig> createConfig(const QString& configFile)
  {
    if (configFile.isEmpty()) {
      return std::make_unique<KConfig>(
        QStringLiteral("projecteurrc"), KConfig::SimpleConfig);
    }
    return std::make_unique<KConfig>(configFile, KConfig::SimpleConfig);
  }

  // -------------------------------------------------------------------------------------------------
  auto loadPresets(KConfig* config)
  {
    std::vector<QString> presets;
    for (const auto& group: config->groupList()) {
      if (group.startsWith(SETTINGS_PRESET_PREFIX)) {
        presets.emplace_back(group.mid(sizeof(SETTINGS_PRESET_PREFIX)-1));
      }
    }
    std::sort(presets.begin(), presets.end());
    return presets;
  }
} // end anonymous namespace


// -------------------------------------------------------------------------------------------------
Settings::Settings(QObject* parent)
  : QObject(parent)
  , m_shapeSettingsRoot(createQmlPropertyMap(this))
{
  auto config = createConfig({});
  m_config = std::make_unique<ProjecteurConfig>(std::move(config));
  m_presetModel = new PresetModel(loadPresets(m_config->config()), this);
  init();
}

// -------------------------------------------------------------------------------------------------
Settings::Settings(const QString& configFile, QObject* parent)
  : QObject(parent)
  , m_shapeSettingsRoot(createQmlPropertyMap(this))
{
  auto config = createConfig(configFile);
  m_config = std::make_unique<ProjecteurConfig>(std::move(config));
  m_presetModel = new PresetModel(loadPresets(m_config->config()), this);
  init();
}

// -------------------------------------------------------------------------------------------------
Settings::~Settings() = default;

// -------------------------------------------------------------------------------------------------
QVariant Settings::readValue(const QString& path, const QVariant& defaultValue) const
{
  const auto entry = configEntry(m_config->config(), path);
  return entry.group.readEntry(entry.key, defaultValue);
}

// -------------------------------------------------------------------------------------------------
void Settings::writeValue(const QString& path, const QVariant& value)
{
  writeConfigValue(m_config->config(), path, value);
  sync();
}

// -------------------------------------------------------------------------------------------------
bool Settings::contains(const QString& path) const
{
  const auto entry = configEntry(m_config->config(), path);
  return entry.group.hasKey(entry.key);
}

// -------------------------------------------------------------------------------------------------
void Settings::remove(const QString& path)
{
  if (!path.contains(QLatin1Char('/'))) {
    KConfigGroup(m_config->config(), path).deleteGroup();
    sync();
    return;
  }
  auto entry = configEntry(m_config->config(), path);
  entry.group.deleteEntry(entry.key);
  sync();
}

// -------------------------------------------------------------------------------------------------
QString Settings::configFileName() const
{
  return m_config->config()->name();
}

// -------------------------------------------------------------------------------------------------
void Settings::save()
{
  if (!m_config->save()) {
    qCWarning(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Could not save settings to '%1'.").arg(configFileName());
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::sync()
{
#if KCONFIG_VERSION >= QT_VERSION_CHECK(6, 33, 0)
  const bool success = m_config->config()->syncNow();
#else
  const bool success = m_config->config()->sync();
#endif

  if (!success) {
    qCWarning(PROJECTEUR_SETTINGS_LOG).noquote()
      << QStringLiteral("Could not save settings to '%1'.").arg(configFileName());
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::init()
{
  const QFileInfo fi(configFileName());

  if (!fi.isReadable()) {
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Settings file '%1' does not exist yet.").arg(configFileName());
  }

  if (fi.exists() && !fi.isWritable()) {
    qCWarning(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Settings file '%1' not writable.").arg(configFileName());
  }

  shapeSettingsInitialize();
  load();
  initializeStringProperties();
}

// -------------------------------------------------------------------------------------------------
void Settings::initializeStringProperties()
{
  auto& map = m_stringPropertyMap;
  // -- spot settings
  map.emplace_back( "spot.overlay", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setOverlayDisabled(!toBool(value)); } } );
  map.emplace_back( "spot.multi-screen", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setMultiScreenOverlayEnabled(toBool(value)); } } );
  map.emplace_back( "spot.size", StringProperty{ StringProperty::Integer,
                    {::settings::ranges::spotSize.min, ::settings::ranges::spotSize.max},
                    [this](const QString& value){ setSpotSize(value.toInt()); } } );
  map.emplace_back( "spot.rotation", StringProperty{ StringProperty::Double,
                    {::settings::ranges::spotRotation.min, ::settings::ranges::spotRotation.max},
                    [this](const QString& value){ setSpotRotation(value.toDouble()); } } );
  QVariantList shapesList;
  for (const auto& shape : spotShapes()) { shapesList.push_back(shape.name()); }
  map.emplace_back( "spot.shape", StringProperty{ StringProperty::StringEnum, shapesList,
    [this](const QString& value){
       for (const auto& shape : spotShapes()) {
         if (shape.name().toLower() == value.toLower()) {
           setSpotShape(shape.qmlComponent());
           break;
         }
       }
    }
  } );

  for (const auto& shape : spotShapes())
  {
    for (const auto& shapeSetting : shape.shapeSettings())
    {
      const auto pm = shapeSettings(shape.name());
      if (!pm || !pm->property(shapeSetting.settingsKey().toLocal8Bit()).isValid()) { continue; }

      if (shapeSetting.defaultValue().metaType().id() != QMetaType::Int) { continue; }

      const auto stringProperty = QString("spot.shape.%1.%2").arg(shape.name().toLower())
                                                             .arg(shapeSetting.settingsKey().toLower());
      map.emplace_back( stringProperty, StringProperty{ StringProperty::Integer,
                         {shapeSetting.minValue().toInt(), shapeSetting.maxValue().toInt()},
                         [pm, shapeSetting](const QString& value) {
                           const int newValue = qMin(qMax(shapeSetting.minValue().toInt(), value.toInt()),
                                                     shapeSetting.maxValue().toInt());
                           pm->setProperty(shapeSetting.settingsKey().toLocal8Bit(), newValue);
                         } } );
    }
  }

  // --- shade
  map.emplace_back( "shade", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setShowSpotShade(toBool(value)); } } );
  map.emplace_back( "shade.opacity", StringProperty{ StringProperty::Double,
                    {::settings::ranges::shadeOpacity.min, ::settings::ranges::shadeOpacity.max},
                    [this](const QString& value){ setShadeOpacity(value.toDouble()); } } );
  map.emplace_back( "shade.color", StringProperty{ StringProperty::Color, {},
                    [this](const QString& value){ setShadeColor(QColor(value)); } } );
  // --- center dot
  map.emplace_back( "dot", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setShowCenterDot(toBool(value)); } } );
  map.emplace_back( "dot.size", StringProperty{ StringProperty::Integer,
                    {::settings::ranges::dotSize.min, ::settings::ranges::dotSize.max},
                    [this](const QString& value){ setDotSize(value.toInt()); } } );
  map.emplace_back( "dot.color", StringProperty{ StringProperty::Color, {},
                    [this](const QString& value){ setDotColor(QColor(value)); } } );
  map.emplace_back( "dot.opacity", StringProperty{ StringProperty::Double,
                    {::settings::ranges::dotOpacity.min, ::settings::ranges::dotOpacity.max},
                    [this](const QString& value){ setDotOpacity(value.toDouble()); } } );
  map.emplace_back( "dot.mode", StringProperty{ StringProperty::StringEnum,
                    {QStringLiteral("solid"), QStringLiteral("diffuse")},
                    [this](const QString& value){ setDotMode(value); } } );
  map.emplace_back( "dot.trail", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setDotTrailEnabled(toBool(value)); } } );
  // --- border
  map.emplace_back( "border", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setShowBorder(toBool(value)); } } );
  map.emplace_back( "border.size", StringProperty{ StringProperty::Integer,
                    {::settings::ranges::borderSize.min, ::settings::ranges::borderSize.max},
                    [this](const QString& value){ setBorderSize(value.toInt()); } } );
  map.emplace_back( "border.color", StringProperty{ StringProperty::Color, {},
                    [this](const QString& value){ setBorderColor(QColor(value)); } } );
  map.emplace_back( "border.opacity", StringProperty{ StringProperty::Double,
                    {::settings::ranges::borderOpacity.min, ::settings::ranges::borderOpacity.max},
                    [this](const QString& value){ setBorderOpacity(value.toDouble()); } } );
  // --- zoom
  map.emplace_back( "zoom", StringProperty{ StringProperty::Bool, {false, true},
                    [this](const QString& value){ setZoomEnabled(toBool(value)); } } );
  map.emplace_back( "zoom.factor", StringProperty{ StringProperty::Double,
                    {::settings::ranges::zoomFactor.min, ::settings::ranges::zoomFactor.max},
                    [this](const QString& value){ setZoomFactor(value.toDouble()); } } );
  map.emplace_back( "zoom.mode", StringProperty{ StringProperty::StringEnum,
                    {QStringLiteral("smooth"), QStringLiteral("text"), QStringLiteral("pixel")},
                    [this](const QString& value){ setZoomMode(value); } } );
}

// -------------------------------------------------------------------------------------------------
const std::vector<std::pair<QString, Settings::StringProperty>>& Settings::stringProperties() const
{
  return m_stringPropertyMap;
}

// -------------------------------------------------------------------------------------------------
const Settings::SettingRange<int>& Settings::spotSizeRange() { return ::settings::ranges::spotSize; }
const Settings::SettingRange<int>& Settings::dotSizeRange() { return ::settings::ranges::dotSize; }
const Settings::SettingRange<double>& Settings::dotOpacityRange() { return settings::ranges::dotOpacity; }
const Settings::SettingRange<double>& Settings::shadeOpacityRange() { return ::settings::ranges::shadeOpacity; }
const Settings::SettingRange<double>& Settings::spotRotationRange() { return ::settings::ranges::spotRotation; }
const Settings::SettingRange<int>& Settings::borderSizeRange() { return settings::ranges::borderSize; }
const Settings::SettingRange<double>& Settings::borderOpacityRange() { return settings::ranges::borderOpacity; }
const Settings::SettingRange<double>& Settings::zoomFactorRange() { return settings::ranges::zoomFactor; }
const Settings::SettingRange<int>& Settings::inputSequenceIntervalRange() { return settings::ranges::inputSequenceInterval; }

// -------------------------------------------------------------------------------------------------
const QList<Settings::SpotShape>& Settings::spotShapes()
{
  static const QList<SpotShape> shapes{
    SpotShape(::settings::defaultValue::spotShape, "Circle", i18n("Circle"), false),
    SpotShape("spotshapes/Square.qml", "Square", i18n("(Rounded) Square"), true,
      {SpotShapeSetting(i18n("Border-radius (%)"), "radius", 20, 0, 100, 0)} ),
    SpotShape("spotshapes/Star.qml", "Star", i18n("Star"), true,
      {SpotShapeSetting(i18n("Star points"), "points", 5, 3, 100, 0),
       SpotShapeSetting(i18n("Inner radius (%)"), "innerRadius", 50, 5, 100, 0)} ),
    SpotShape("spotshapes/Ngon.qml", "Ngon", i18n("N-gon"), true,
      {SpotShapeSetting(i18n("Sides"), "sides", 3, 3, 100, 0)} ) };
  return shapes;
}

// -------------------------------------------------------------------------------------------------
Settings::SpotlightSettings Settings::spotlightSettings() const
{
  SpotlightSettings values{
    {::settings::showSpotShade, m_showSpotShade},
    {::settings::spotSize, m_spotSize},
    {::settings::showCenterDot, m_showCenterDot},
    {::settings::dotSize, m_dotSize},
    {::settings::dotColor, m_dotColor},
    {::settings::dotOpacity, m_dotOpacity},
    {::settings::dotMode, m_dotMode},
    {::settings::dotTrailEnabled, m_dotTrailEnabled},
    {::settings::shadeColor, m_shadeColor},
    {::settings::shadeOpacity, m_shadeOpacity},
    {::settings::cursor, static_cast<int>(m_cursor)},
    {::settings::spotShape, m_spotShape},
    {::settings::spotRotation, m_spotRotation},
    {::settings::showBorder, m_showBorder},
    {::settings::borderColor, m_borderColor},
    {::settings::borderSize, m_borderSize},
    {::settings::borderOpacity, m_borderOpacity},
    {::settings::zoomEnabled, m_zoomEnabled},
    {::settings::zoomFactor, m_zoomFactor},
    {::settings::zoomMode, m_zoomMode},
    {::settings::multiScreenOverlay, m_multiScreenOverlayEnabled},
  };

  for (const auto& shape : spotShapes())
  {
    const auto propertyMap = m_shapeSettings.find(shape.name());
    if (propertyMap == m_shapeSettings.cend()) { continue; }

    for (const auto& setting : shape.shapeSettings()) {
      values.insert(QString("Shape.%1/%2").arg(shape.name(), setting.settingsKey()),
                    propertyMap->second->property(setting.settingsKey().toLocal8Bit()));
    }
  }
  return values;
}

// -------------------------------------------------------------------------------------------------
Settings::SpotlightSettings Settings::defaultSpotlightSettings()
{
  SpotlightSettings values{
    {::settings::showSpotShade, ::settings::defaultValue::showSpotShade},
    {::settings::spotSize, ::settings::defaultValue::spotSize},
    {::settings::showCenterDot, ::settings::defaultValue::showCenterDot},
    {::settings::dotSize, ::settings::defaultValue::dotSize},
    {::settings::dotColor, QColor(::settings::defaultValue::dotColor)},
    {::settings::dotOpacity, ::settings::defaultValue::dotOpacity},
    {::settings::dotMode, QString(::settings::defaultValue::dotMode)},
    {::settings::dotTrailEnabled, ::settings::defaultValue::dotTrailEnabled},
    {::settings::shadeColor, QColor(::settings::defaultValue::shadeColor)},
    {::settings::shadeOpacity, ::settings::defaultValue::shadeOpacity},
    {::settings::cursor, static_cast<int>(::settings::defaultValue::cursor)},
    {::settings::spotShape, QString(::settings::defaultValue::spotShape)},
    {::settings::spotRotation, ::settings::defaultValue::spotRotation},
    {::settings::showBorder, ::settings::defaultValue::showBorder},
    {::settings::borderColor, QColor(::settings::defaultValue::borderColor)},
    {::settings::borderSize, ::settings::defaultValue::borderSize},
    {::settings::borderOpacity, ::settings::defaultValue::borderOpacity},
    {::settings::zoomEnabled, ::settings::defaultValue::zoomEnabled},
    {::settings::zoomFactor, ::settings::defaultValue::zoomFactor},
    {::settings::zoomMode, QString(::settings::defaultValue::zoomMode)},
    {::settings::multiScreenOverlay, ::settings::defaultValue::multiScreenOverlay},
  };

  for (const auto& shape : spotShapes()) {
    for (const auto& setting : shape.shapeSettings()) {
      values.insert(QString("Shape.%1/%2").arg(shape.name(), setting.settingsKey()),
                    setting.defaultValue());
    }
  }
  return values;
}

// -------------------------------------------------------------------------------------------------
void Settings::setSpotlightSettings(const SpotlightSettings& values)
{
  setShowSpotShade(values.value(::settings::showSpotShade, m_showSpotShade).toBool());
  setSpotSize(values.value(::settings::spotSize, m_spotSize).toInt());
  setShowCenterDot(values.value(::settings::showCenterDot, m_showCenterDot).toBool());
  setDotSize(values.value(::settings::dotSize, m_dotSize).toInt());
  setDotColor(values.value(::settings::dotColor, m_dotColor).value<QColor>());
  setDotOpacity(values.value(::settings::dotOpacity, m_dotOpacity).toDouble());
  setDotMode(values.value(::settings::dotMode, m_dotMode).toString());
  setDotTrailEnabled(values.value(::settings::dotTrailEnabled, m_dotTrailEnabled).toBool());
  setShadeColor(values.value(::settings::shadeColor, m_shadeColor).value<QColor>());
  setShadeOpacity(values.value(::settings::shadeOpacity, m_shadeOpacity).toDouble());
  setCursor(static_cast<Qt::CursorShape>(
    values.value(::settings::cursor, static_cast<int>(m_cursor)).toInt()));
  setSpotShape(values.value(::settings::spotShape, m_spotShape).toString());
  setSpotRotation(values.value(::settings::spotRotation, m_spotRotation).toDouble());
  setShowBorder(values.value(::settings::showBorder, m_showBorder).toBool());
  setBorderColor(values.value(::settings::borderColor, m_borderColor).value<QColor>());
  setBorderSize(values.value(::settings::borderSize, m_borderSize).toInt());
  setBorderOpacity(values.value(::settings::borderOpacity, m_borderOpacity).toDouble());
  setZoomEnabled(values.value(::settings::zoomEnabled, m_zoomEnabled).toBool());
  setZoomFactor(values.value(::settings::zoomFactor, m_zoomFactor).toDouble());
  setZoomMode(values.value(::settings::zoomMode, m_zoomMode).toString());
  setMultiScreenOverlayEnabled(
    values.value(::settings::multiScreenOverlay, m_multiScreenOverlayEnabled).toBool());

  for (const auto& shape : spotShapes())
  {
    auto* propertyMap = shapeSettings(shape.name());
    if (!propertyMap) { continue; }

    for (const auto& setting : shape.shapeSettings()) {
      const auto key = QString("Shape.%1/%2").arg(shape.name(), setting.settingsKey());
      propertyMap->setProperty(
        setting.settingsKey().toLocal8Bit(),
        values.value(key, propertyMap->property(setting.settingsKey().toLocal8Bit())));
    }
  }
}

// -------------------------------------------------------------------------------------------------
KCoreConfigSkeleton* Settings::configSkeleton() const
{
  return m_config.get();
}

// -------------------------------------------------------------------------------------------------
void Settings::setDefaults()
{
  setShowSpotShade(settings::defaultValue::showSpotShade);
  setSpotSize(settings::defaultValue::spotSize);
  setShowCenterDot(settings::defaultValue::showCenterDot);
  setDotSize(settings::defaultValue::dotSize);
  setDotColor(QColor(settings::defaultValue::dotColor));
  setDotOpacity(settings::defaultValue::dotOpacity);
  setDotMode(settings::defaultValue::dotMode);
  setDotTrailEnabled(settings::defaultValue::dotTrailEnabled);
  setShadeColor(QColor(settings::defaultValue::shadeColor));
  setShadeOpacity(settings::defaultValue::shadeOpacity);
  setCursor(settings::defaultValue::cursor);
  setSpotShape(settings::defaultValue::spotShape);
  setSpotRotation(settings::defaultValue::spotRotation);
  setShowBorder(settings::defaultValue::showBorder);
  setBorderColor(settings::defaultValue::borderColor);
  setBorderSize(settings::defaultValue::borderSize);
  setBorderOpacity(settings::defaultValue::borderOpacity);
  setZoomEnabled(settings::defaultValue::zoomEnabled);
  setZoomFactor(settings::defaultValue::zoomFactor);
  setZoomMode(settings::defaultValue::zoomMode);
  setMultiScreenOverlayEnabled(settings::defaultValue::multiScreenOverlay);
  shapeSettingsSetDefaults();
}

// -------------------------------------------------------------------------------------------------
void Settings::shapeSettingsSetDefaults()
{
  for (const auto& shape : spotShapes())
  {
    for (const auto& settingDefinition : shape.shapeSettings())
    {
      if (auto propertyMap = shapeSettings(shape.name()))
      {
        const QString& key = settingDefinition.settingsKey();
        if (propertyMap->property(key.toLocal8Bit()).isValid()) {
          propertyMap->setProperty(key.toLocal8Bit(), settingDefinition.defaultValue());
        } else {
          propertyMap->insert(key, settingDefinition.defaultValue());
        }
      }
    }
  }
  shapeSettingsPopulateRoot();
}

// -------------------------------------------------------------------------------------------------
void Settings::shapeSettingsLoad(const QString& preset)
{
  const auto section = preset.size() ? presetSection(preset) : "";

  for (const auto& shape : spotShapes())
  {
    for (const auto& settingDefinition : shape.shapeSettings())
    {
      if (auto propertyMap = shapeSettings(shape.name()))
      {
        const QString& key = settingDefinition.settingsKey();
        const QString settingsKey = section + QString("Shape.%1/%2").arg(shape.name()).arg(key);
        const QVariant loadedValue = readValue(settingsKey, settingDefinition.defaultValue());

        if (settingDefinition.defaultValue().metaType().id() == QMetaType::Int // Currently only int shape settings supported
            && settingDefinition.defaultValue() != loadedValue) {
          qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << QString("spot.shape.%1.%2 = ").arg(shape.name().toLower(), key) << loadedValue.toInt();
        }

        if (propertyMap->property(key.toLocal8Bit()).isValid()) {
          propertyMap->setProperty(key.toLocal8Bit(), loadedValue);
        } else {
          propertyMap->insert(key, loadedValue);
        }
      }
    }
  }
  shapeSettingsPopulateRoot();
}

// -------------------------------------------------------------------------------------------------
void Settings::shapeSettingsSavePreset(const QString& preset)
{
  const auto section = preset.size() ? presetSection(preset) : "";

  for (const auto& shape : spotShapes())
  {
    for (const auto& settingDefinition : shape.shapeSettings())
    {
      if (auto propertyMap = shapeSettings(shape.name()))
      {
        const QString& key = settingDefinition.settingsKey();
        const QString settingsKey = section + QString("Shape.%1/%2").arg(shape.name()).arg(key);
        writeValue(settingsKey, propertyMap->property(key.toLocal8Bit()));
      }
    }
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::shapeSettingsInitialize()
{
  for (const auto& shape : spotShapes())
  {
    if (shape.shapeSettings().size() && m_shapeSettings.count(shape.name()) == 0)
    {
      auto pm = createQmlPropertyMap(this);
      connect(pm, &QQmlPropertyMap::valueChanged, this,
      [this, shape, pm](const QString& key, const QVariant& value)
      {
        const auto& s = shape.shapeSettings();
        auto it = std::find_if(s.cbegin(), s.cend(), [&key](const SpotShapeSetting& sss) {
          return key == sss.settingsKey();
        });

        if (it != s.cend())
        {
          if (it->defaultValue().metaType().id() == QMetaType::Int)
          {
            const auto setValue = value.toInt();
            const auto min = it->minValue().toInt();
            const auto max = it->maxValue().toInt();
            const auto newValue = qMin(qMax(min, setValue), max);
            if (newValue != setValue) {
              pm->setProperty(key.toLocal8Bit(), newValue);
            }
            qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << QString("spot.shape.%1.%2 = ").arg(shape.name().toLower(), it->settingsKey())
                                 << setValue;
            writeValue(QString("Shape.%1/%2").arg(shape.name()).arg(key), newValue);
          }
        }
      });
      m_shapeSettings.emplace(shape.name(), pm);
    }
  }
  shapeSettingsPopulateRoot();
}

// -------------------------------------------------------------------------------------------------
void Settings::loadPreset(const QString& preset)
{
  if (m_presetModel->hasPreset(preset))
  {
    load(preset);
    emit presetLoaded(preset);
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::removePreset(const QString& preset)
{
  m_presetModel->removePreset(preset);
  remove(presetSection(preset, false));
}

// -------------------------------------------------------------------------------------------------
const std::vector<QString>& Settings::presets() const
{
  return m_presetModel->presets();
}

// -------------------------------------------------------------------------------------------------
PresetModel* Settings::presetModel()
{
  return m_presetModel;
}

// -------------------------------------------------------------------------------------------------
void Settings::load(const QString& preset)
{
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Loading values from config:") << configFileName()
                       << (preset.size() ? QString("(%1)").arg(preset) : "");

  if (preset.isEmpty())
  {
    setShowSpotShade(m_config->showSpotShade());
    setSpotSize(m_config->spotSize());
    setShowCenterDot(m_config->showCenterDot());
    setDotSize(m_config->dotSize());
    setDotColor(m_config->dotColor());
    setDotOpacity(m_config->dotOpacity());
    setDotMode(m_config->dotMode());
    setDotTrailEnabled(m_config->dotTrailEnabled());
    setShadeColor(m_config->shadeColor());
    setShadeOpacity(m_config->shadeOpacity());
    setCursor(static_cast<Qt::CursorShape>(m_config->cursor()));
    setSpotShape(m_config->spotShape());
    setSpotRotation(m_config->spotRotation());
    setShowBorder(m_config->showBorder());
    setBorderColor(m_config->borderColor());
    setBorderSize(m_config->borderSize());
    setBorderOpacity(m_config->borderOpacity());
    setZoomEnabled(m_config->zoomEnabled());
    setZoomFactor(m_config->zoomFactor());
    setZoomMode(m_config->zoomMode());
    setMultiScreenOverlayEnabled(m_config->multiScreenOverlay());
    shapeSettingsLoad();
    return;
  }

  const auto s = preset.size() ? presetSection(preset) : "";
  setShowSpotShade(readValue(s+::settings::showSpotShade, settings::defaultValue::showSpotShade).toBool());
  setSpotSize(readValue(s+::settings::spotSize, settings::defaultValue::spotSize).toInt());
  setShowCenterDot(readValue(s+::settings::showCenterDot, settings::defaultValue::showCenterDot).toBool());
  setDotSize(readValue(s+::settings::dotSize, settings::defaultValue::dotSize).toInt());
  setDotColor(readValue(s+::settings::dotColor, QColor(settings::defaultValue::dotColor)).value<QColor>());
  setDotOpacity(readValue(s+::settings::dotOpacity, settings::defaultValue::dotOpacity).toDouble());
  setDotMode(readValue(s+::settings::dotMode, settings::defaultValue::dotMode).toString());
  setDotTrailEnabled(readValue(s+::settings::dotTrailEnabled, settings::defaultValue::dotTrailEnabled).toBool());
  setShadeColor(readValue(s+::settings::shadeColor, QColor(settings::defaultValue::shadeColor)).value<QColor>());
  setShadeOpacity(readValue(s+::settings::shadeOpacity, settings::defaultValue::shadeOpacity).toDouble());
  setCursor(static_cast<Qt::CursorShape>(readValue(s+::settings::cursor, static_cast<int>(settings::defaultValue::cursor)).toInt()));
  setSpotShape(readValue(s+::settings::spotShape, settings::defaultValue::spotShape).toString());
  setSpotRotation(readValue(s+::settings::spotRotation, settings::defaultValue::spotRotation).toDouble());
  setShowBorder(readValue(s+::settings::showBorder, settings::defaultValue::showBorder).toBool());
  setBorderColor(readValue(s+::settings::borderColor, QColor(settings::defaultValue::borderColor)).value<QColor>());
  setBorderSize(readValue(s+::settings::borderSize, settings::defaultValue::borderSize).toInt());
  setBorderOpacity(readValue(s+::settings::borderOpacity, settings::defaultValue::borderOpacity).toDouble());
  setZoomEnabled(readValue(s+::settings::zoomEnabled, settings::defaultValue::zoomEnabled).toBool());
  setZoomFactor(readValue(s+::settings::zoomFactor, settings::defaultValue::zoomFactor).toDouble());
  setZoomMode(readValue(s+::settings::zoomMode, settings::defaultValue::zoomMode).toString());
  setMultiScreenOverlayEnabled(readValue(s+::settings::multiScreenOverlay, settings::defaultValue::multiScreenOverlay).toBool());
  shapeSettingsLoad(preset);
}

// -------------------------------------------------------------------------------------------------
void Settings::savePreset(const QString& preset)
{
  const auto section = presetSection(preset);

  writeValue(section+::settings::showSpotShade, m_showSpotShade);
  writeValue(section+::settings::spotSize, m_spotSize);
  writeValue(section+::settings::showCenterDot, m_showCenterDot);
  writeValue(section+::settings::dotSize, m_dotSize);
  writeValue(section+::settings::dotColor, m_dotColor);
  writeValue(section+::settings::dotOpacity, m_dotOpacity);
  writeValue(section+::settings::dotMode, m_dotMode);
  writeValue(section+::settings::dotTrailEnabled, m_dotTrailEnabled);
  writeValue(section+::settings::shadeColor, m_shadeColor);
  writeValue(section+::settings::shadeOpacity, m_shadeOpacity);
  writeValue(section+::settings::cursor, static_cast<int>(m_cursor));
  writeValue(section+::settings::spotShape, m_spotShape);
  writeValue(section+::settings::spotRotation, m_spotRotation);
  writeValue(section+::settings::showBorder, m_showBorder);
  writeValue(section+::settings::borderColor, m_borderColor);
  writeValue(section+::settings::borderSize, m_borderSize);
  writeValue(section+::settings::borderOpacity, m_borderOpacity);
  writeValue(section+::settings::zoomEnabled, m_zoomEnabled);
  writeValue(section+::settings::zoomFactor, m_zoomFactor);
  writeValue(section+::settings::zoomMode, m_zoomMode);
  writeValue(section+::settings::multiScreenOverlay, m_multiScreenOverlayEnabled);
  shapeSettingsSavePreset(preset);

  m_presetModel->addPreset(preset);
  emit presetLoaded(preset);
}

// -------------------------------------------------------------------------------------------------
void Settings::setShowSpotShade(bool show)
{
  if (show == m_showSpotShade) { return; }

  m_showSpotShade = show;
  m_config->setShowSpotShade(m_showSpotShade);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "shade =" << m_showSpotShade;
  emit showSpotShadeChanged(m_showSpotShade);
}

// -------------------------------------------------------------------------------------------------
void Settings::setSpotSize(int size)
{
  if (size == m_spotSize) { return; }

  m_spotSize = qMin(qMax(::settings::ranges::spotSize.min, size), ::settings::ranges::spotSize.max);
  m_config->setSpotSize(m_spotSize);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "spot.size =" << m_spotSize;
  emit spotSizeChanged(m_spotSize);
}

// -------------------------------------------------------------------------------------------------
void Settings::setShowCenterDot(bool show)
{
  if (show == m_showCenterDot) { return; }

  m_showCenterDot = show;
  m_config->setShowCenterDot(m_showCenterDot);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot =" << m_showCenterDot;
  emit showCenterDotChanged(m_showCenterDot);
}

// -------------------------------------------------------------------------------------------------
void Settings::setDotSize(int size)
{
  if (size == m_dotSize) { return; }

  m_dotSize = qMin(qMax(::settings::ranges::dotSize.min, size), ::settings::ranges::dotSize.max);
  m_config->setDotSize(m_dotSize);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot.size =" << m_dotSize;
  emit dotSizeChanged(m_dotSize);
}

// -------------------------------------------------------------------------------------------------
void Settings::setDotColor(const QColor& color)
{
  if (color == m_dotColor) { return; }

  m_dotColor = color;
  m_config->setDotColor(m_dotColor);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot.color =" << m_dotColor.name();
  emit dotColorChanged(m_dotColor);
}

// -------------------------------------------------------------------------------------------------
void Settings::setDotOpacity(double opacity)
{
  if (opacity > m_dotOpacity || opacity < m_dotOpacity)
  {
    m_dotOpacity = qMin(qMax(::settings::ranges::dotOpacity.min, opacity), ::settings::ranges::dotOpacity.max);
    m_config->setDotOpacity(m_dotOpacity);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot.opacity = " << m_dotOpacity;
    emit dotOpacityChanged(m_dotOpacity);
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::setDotMode(const QString& mode)
{
  const auto normalizedMode = mode.toLower();
  if (!isDotMode(normalizedMode) || normalizedMode == m_dotMode) { return; }

  m_dotMode = normalizedMode;
  m_config->setDotMode(m_dotMode);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot.mode = " << m_dotMode;
  emit dotModeChanged(m_dotMode);
}

// -------------------------------------------------------------------------------------------------
void Settings::setDotTrailEnabled(bool enabled)
{
  if (enabled == m_dotTrailEnabled) { return; }

  m_dotTrailEnabled = enabled;
  m_config->setDotTrailEnabled(m_dotTrailEnabled);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "dot.trail = " << m_dotTrailEnabled;
  emit dotTrailEnabledChanged(m_dotTrailEnabled);
}

// -------------------------------------------------------------------------------------------------
void Settings::setShadeColor(const QColor& color)
{
  if (color == m_shadeColor) { return; }

  m_shadeColor = color;
  m_config->setShadeColor(m_shadeColor);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "shade.color =" << m_shadeColor.name();
  emit shadeColorChanged(m_shadeColor);
}

// -------------------------------------------------------------------------------------------------
void Settings::setShadeOpacity(double opacity)
{
  if (opacity > m_shadeOpacity || opacity < m_shadeOpacity)
  {
    m_shadeOpacity = qMin(qMax(::settings::ranges::shadeOpacity.min, opacity), ::settings::ranges::shadeOpacity.max);
    m_config->setShadeOpacity(m_shadeOpacity);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "shade.opacity = " << m_shadeOpacity;
    emit shadeOpacityChanged(m_shadeOpacity);
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::setCursor(Qt::CursorShape cursor)
{
  if (cursor == m_cursor) { return; }

  m_cursor = qMin(qMax(static_cast<Qt::CursorShape>(0), cursor), Qt::LastCursor);
  m_config->setCursor(static_cast<int>(m_cursor));
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "cursor = " << m_cursor;
  emit cursorChanged(m_cursor);
}

// -------------------------------------------------------------------------------------------------
void Settings::setSpotShape(const QString& spotShapeQmlComponent)
{
  if (m_spotShape == spotShapeQmlComponent) { return; }

  const auto it = std::find_if(spotShapes().cbegin(), spotShapes().cend(),
  [&spotShapeQmlComponent](const SpotShape& s) {
    return s.qmlComponent() == spotShapeQmlComponent;
  });

  if (it != spotShapes().cend()) {
    m_spotShape = it->qmlComponent();
    m_config->setSpotShape(m_spotShape);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "spot.shape = " << m_spotShape;
    emit spotShapeChanged(m_spotShape);
    setSpotRotationAllowed(it->allowRotation());
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::setSpotRotation(double rotation)
{
  if (rotation > m_spotRotation || rotation < m_spotRotation)
  {
    m_spotRotation = qMin(qMax(::settings::ranges::spotRotation.min, rotation), ::settings::ranges::spotRotation.max);
    m_config->setSpotRotation(m_spotRotation);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "spot.rotation = " << m_spotRotation;
    emit spotRotationChanged(m_spotRotation);
  }
}

// -------------------------------------------------------------------------------------------------
QObject* Settings::shapeSettingsRootObject()
{
  return m_shapeSettingsRoot;
}

// -------------------------------------------------------------------------------------------------
QQmlPropertyMap* Settings::shapeSettings(const QString &shapeName)
{
  const auto it = m_shapeSettings.find(shapeName);
  if (it != m_shapeSettings.cend()) {
    return it->second;
  }
  return nullptr;
}

// -------------------------------------------------------------------------------------------------
void Settings::shapeSettingsPopulateRoot()
{
  for (const auto& item : m_shapeSettings)
  {
    if (m_shapeSettingsRoot->property(item.first.toLocal8Bit()).isValid()) {
      m_shapeSettingsRoot->setProperty(item.first.toLocal8Bit(), QVariant::fromValue(item.second));
    } else {
      m_shapeSettingsRoot->insert(item.first, QVariant::fromValue(item.second));
    }
  }
}

// -------------------------------------------------------------------------------------------------
bool Settings::spotRotationAllowed() const
{
  return m_spotRotationAllowed;
}

// -------------------------------------------------------------------------------------------------
void Settings::setSpotRotationAllowed(bool allowed)
{
  if (allowed == m_spotRotationAllowed) { return; }

  m_spotRotationAllowed = allowed;
  emit spotRotationAllowedChanged(allowed);
}

// -------------------------------------------------------------------------------------------------
void Settings::setShowBorder(bool show)
{
  if (show == m_showBorder) { return; }

  m_showBorder = show;
  m_config->setShowBorder(m_showBorder);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "border = " << m_showBorder;
  emit showBorderChanged(m_showBorder);
}

// -------------------------------------------------------------------------------------------------
void Settings::setBorderColor(const QColor& color)
{
  if (color == m_borderColor) { return; }

  m_borderColor = color;
  m_config->setBorderColor(m_borderColor);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "border.color = " << m_borderColor.name();
  emit borderColorChanged(m_borderColor);
}

// -------------------------------------------------------------------------------------------------
void Settings::setBorderSize(int size)
{
  if (size == m_borderSize) { return; }

  m_borderSize = qMin(qMax(::settings::ranges::borderSize.min, size), ::settings::ranges::borderSize.max);
  m_config->setBorderSize(m_borderSize);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "border.size = " << m_borderSize;
  emit borderSizeChanged(m_borderSize);
}

// -------------------------------------------------------------------------------------------------
void Settings::setBorderOpacity(double opacity)
{
  if (opacity > m_borderOpacity || opacity < m_borderOpacity)
  {
    m_borderOpacity = qMin(qMax(::settings::ranges::borderOpacity.min, opacity), ::settings::ranges::borderOpacity.max);
    m_config->setBorderOpacity(m_borderOpacity);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "border.opacity = " << m_borderOpacity;
    emit borderOpacityChanged(m_borderOpacity);
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::setZoomEnabled(bool enabled)
{
  if (enabled == m_zoomEnabled) { return; }

  m_zoomEnabled = enabled;
  m_config->setZoomEnabled(m_zoomEnabled);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "zoom = " << m_zoomEnabled;
  emit zoomEnabledChanged(m_zoomEnabled);
}

// -------------------------------------------------------------------------------------------------
void Settings::setZoomFactor(double factor)
{
  if (factor > m_zoomFactor || factor < m_zoomFactor)
  {
    m_zoomFactor = qMin(qMax(::settings::ranges::zoomFactor.min, factor), ::settings::ranges::zoomFactor.max);
    m_config->setZoomFactor(m_zoomFactor);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "zoom.factor = " << m_zoomFactor;
    emit zoomFactorChanged(m_zoomFactor);
  }
}

// -------------------------------------------------------------------------------------------------
void Settings::setZoomMode(const QString& mode)
{
  const auto normalizedMode = mode.trimmed().toLower();
  if (!isZoomMode(normalizedMode) || normalizedMode == m_zoomMode) { return; }

  m_zoomMode = normalizedMode;
  m_config->setZoomMode(m_zoomMode);
  save();
  qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "zoom.mode = " << m_zoomMode;
  emit zoomModeChanged(m_zoomMode);
}

// -------------------------------------------------------------------------------------------------
void Settings::setMultiScreenOverlayEnabled(bool enabled)
{
    if (m_multiScreenOverlayEnabled == enabled) { return; }
    m_multiScreenOverlayEnabled = enabled;
    m_config->setMultiScreenOverlay(m_multiScreenOverlayEnabled);
    save();
    qCDebug(PROJECTEUR_SETTINGS_LOG).noquote() << "multi-screen-overlay = " << m_multiScreenOverlayEnabled;
    emit multiScreenOverlayEnabledChanged(m_multiScreenOverlayEnabled);
}

// -------------------------------------------------------------------------------------------------
void Settings::setOverlayDisabled(bool disabled)
{
  if (m_overlayDisabled == disabled) { return; }
  m_overlayDisabled = disabled;
  emit overlayDisabledChanged(m_overlayDisabled);
}

// -------------------------------------------------------------------------------------------------
QString Settings::StringProperty::typeToString(Type type)
{
  switch(type) {
  case Type::Bool: return "Bool";
  case Type::Color: return "Color";
  case Type::Double: return "Double";
  case Type::Integer: return "Integer";
  case Type::StringEnum: return "Value";
  }
  return QString();
}

// -------------------------------------------------------------------------------------------------
void Settings::setDeviceInputSeqInterval(const DeviceId& dId, int intervalMs)
{
  const auto v = qMin(qMax(::settings::ranges::inputSequenceInterval.min, intervalMs),
                           ::settings::ranges::inputSequenceInterval.max);
  writeValue(settingsKey(dId, ::settings::inputSequenceInterval), v);
}

// -------------------------------------------------------------------------------------------------
int Settings::deviceInputSeqInterval(const DeviceId& dId) const
{
  const auto value = readValue(settingsKey(dId, ::settings::inputSequenceInterval),
                                       ::settings::defaultValue::inputSequenceInterval).toInt();
  return qMin(qMax(::settings::ranges::inputSequenceInterval.min, value),
                   ::settings::ranges::inputSequenceInterval.max);
}

// -------------------------------------------------------------------------------------------------
void Settings::setDeviceInputMapConfig(const DeviceId& dId, const InputMapConfig& imc)
{
  QByteArray serialized;
  QDataStream stream(&serialized, QIODevice::WriteOnly);
  stream.setVersion(QDataStream::Qt_6_0);
  stream << inputMapFormatVersion << quint32(imc.size());
  for (const auto& item : imc)
  {
    stream << item.first << item.second;
  }
  writeValue(settingsKey(dId, inputMapConfigDataKey), serialized);
}

// -------------------------------------------------------------------------------------------------
InputMapConfig Settings::getDeviceInputMapConfig(const DeviceId& dId)
{
  InputMapConfig cfg;

  const auto serialized =
    readValue(settingsKey(dId, inputMapConfigDataKey), QByteArray()).toByteArray();
  if (serialized.isEmpty()) {
    return cfg;
  }

  QDataStream stream(serialized);
  stream.setVersion(QDataStream::Qt_6_0);
  quint32 version = 0;
  quint32 size = 0;
  stream >> version >> size;
  if (version != inputMapFormatVersion || size > 1024) {
    qCWarning(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Ignoring unsupported device input mapping data.");
    return cfg;
  }

  for (quint32 i = 0; i < size; ++i)
  {
    KeyEventSequence sequence;
    MappedAction mappedAction;
    stream >> sequence >> mappedAction;
    if (stream.status() != QDataStream::Ok || !mappedAction.action) {
      qCWarning(PROJECTEUR_SETTINGS_LOG).noquote() << QStringLiteral("Ignoring invalid device input mapping data.");
      return {};
    }
    if (mappedAction.action->type() == Action::Type::ScrollHorizontal) {
      mappedAction.action = GlobalActions::scrollHorizontal();
    } else if (mappedAction.action->type() == Action::Type::ScrollVertical) {
      mappedAction.action = GlobalActions::scrollVertical();
    } else if (mappedAction.action->type() == Action::Type::VolumeControl) {
      mappedAction.action = GlobalActions::volumeControl();
    }
    cfg.emplace(std::move(sequence), std::move(mappedAction));
  }

  return cfg;
}

// -------------------------------------------------------------------------------------------------
void Settings::setDevicePresentationTimerHapticStrength(const DeviceId& dId, int strength)
{
  writeValue(
    settingsKey(dId, ::settings::presentationTimerHapticStrength),
    std::clamp(strength, 0, 100));
}

// -------------------------------------------------------------------------------------------------
int Settings::devicePresentationTimerHapticStrength(const DeviceId& dId) const
{
  const auto deviceKey = settingsKey(dId, ::settings::presentationTimerHapticStrength);
  if (contains(deviceKey)) {
    return std::clamp(readValue(deviceKey).toInt(), 0, 100);
  }

  return ::settings::defaultValue::presentationTimerHapticStrength;
}

// -------------------------------------------------------------------------------------------------
void Settings::setPresentationTimerEnabled(bool enabled)
{
  m_config->setPresentationTimerEnabled(enabled);
  save();
}

// -------------------------------------------------------------------------------------------------
bool Settings::presentationTimerEnabled() const
{
  return m_config->presentationTimerEnabled();
}

// -------------------------------------------------------------------------------------------------
void Settings::setPresentationTimerDurationSeconds(int seconds)
{
  m_config->setPresentationTimerDurationSeconds(seconds);
  save();
}

// -------------------------------------------------------------------------------------------------
int Settings::presentationTimerDurationSeconds() const
{
  return m_config->presentationTimerDurationSeconds();
}

// -------------------------------------------------------------------------------------------------
PresetModel::PresetModel(QObject* parent)
  : PresetModel({}, parent)
{}

// -------------------------------------------------------------------------------------------------
PresetModel::PresetModel(std::vector<QString>&& presets, QObject* parent)
  : QAbstractListModel(parent)
  , m_presets(std::move(presets))
{
  std::sort(m_presets.begin(), m_presets.end());
}

// -------------------------------------------------------------------------------------------------
int PresetModel::rowCount(const QModelIndex& parent) const
{
  return (parent == QModelIndex()) ? m_presets.size() + 1 : 0;
}

// -------------------------------------------------------------------------------------------------
QVariant PresetModel::data(const QModelIndex& index, int role) const
{
  if (index.row() > static_cast<int>(m_presets.size())) {
    return QVariant();
  }

  if (role == Qt::DisplayRole)
  {
    if (index.row() == 0) {
      return i18n("Current Settings");
    }

    return m_presets[index.row()-1];
  }

  if (role == Qt::FontRole && index.row() == 0)
  {
    QFont f;
    f.setItalic(true);
    return f;
  }

  if (role == Qt::ForegroundRole && index.row() == 0) {
    return QColor(QGuiApplication::palette().color(QPalette::Disabled, QPalette::Text));
  }

  return QVariant();
}

// -------------------------------------------------------------------------------------------------
void PresetModel::addPreset(const QString& preset)
{
  const auto lb = std::lower_bound(m_presets.begin(), m_presets.end(), preset);
  if (lb != m_presets.end() && *lb == preset) { return; } // Already exists

  const auto insertRow = std::distance(m_presets.begin(), lb) + 1;
  beginInsertRows(QModelIndex(), insertRow, insertRow);
  m_presets.emplace(lb, preset);
  endInsertRows();
}

// -------------------------------------------------------------------------------------------------
bool PresetModel::hasPreset(const QString& preset) const
{
  return (std::find(m_presets.cbegin(), m_presets.cend(), preset) != m_presets.cend());
}

// -------------------------------------------------------------------------------------------------
void PresetModel::removePreset(const QString& preset)
{
  const auto r = std::equal_range(m_presets.begin(), m_presets.end(), preset);
  const auto count = std::distance(r.first, r.second);
  if (count == 0) { return; }

  const auto startRow = std::distance(m_presets.begin(), r.first) + 1;

  beginRemoveRows(QModelIndex(), startRow, startRow + count - 1);
  m_presets.erase(r.first, r.second);
  endRemoveRows();
}
