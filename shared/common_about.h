#pragma once

//
// Common branding and about page macro for all foobar2000 macOS components
//

#define COMPONENT_SOURCE_URL "https://github.com/sircoderin/foobar2000-mac-revamp"
#define COMPONENT_CREDIT "Builds on Jenda Legenda's fb2k-components-mac-suite (MIT)."
#define COMPONENT_COPYRIGHT "Copyright (c) 2026 foobar2000-mac-revamp contributors"

//
// Macro for DECLARE_COMPONENT_VERSION with unified branding
//
// Usage:
//   COMPONENT_ABOUT(
//       "My Extension",
//       "1.0.0",
//       "Description of the extension.\n\n"
//       "Features:\n"
//       "- Feature 1\n"
//       "- Feature 2"
//   );
//
#define COMPONENT_ABOUT(name, version, description) \
    DECLARE_COMPONENT_VERSION(name, version, \
        description "\n\n" \
        "Source: " COMPONENT_SOURCE_URL "\n" \
        COMPONENT_CREDIT "\n" \
        COMPONENT_COPYRIGHT)
