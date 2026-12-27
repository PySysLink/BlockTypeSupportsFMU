#include <PySysLinkBase/IBlockFactory.h>
#include "BlockFactoryFMU.h"
#include <PySysLinkBase/Logging.h>

extern "C" void RegisterBlockFactories(std::map<std::string, std::shared_ptr<PySysLinkBase::IBlockFactory>>& registry, std::map<std::string, PySysLinkBase::ConfigurationValue> pluginConfiguration) {
    registry["BasicFMU"] = std::make_shared<BlockTypeSupports::BasicFMUSupport::BlockFactoryFMU>(pluginConfiguration);
}

PSL_DEFINE_PLUGIN_LOGGER("plugin/fmu");
