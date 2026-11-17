# SPDX-License-Identifier: Apache-2.0
# Copyright 2022 Chair of EDA, Technical University of Munich

set(ADD_SOURCES_${VP}
    ${ADD_SOURCES_${VP}}
    #${CMAKE_CURRENT_SOURCE_DIR}/vp/vp.cpp
    #${CMAKE_CURRENT_SOURCE_DIR}/vp/soc.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vp/rtlcpu.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vp/transmuxer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vp/transmuxer_bhv_switchdown.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vp/transmuxer_bhv_switchup.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/vp/transmuxer_bhv_checkpoint.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/pf/plugin/rtltrace.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/pf/plugin/runtime.cpp
    PARENT_SCOPE
)

set(ADD_PUBLIC_INCLUDES_${VP}
    ${ADD_PUBLIC_INCLUDES_${VP}}
    PARENT_SCOPE
)

set(ADD_PRIVATE_INCLUDES_${VP}
    ${ADD_PRIVATE_INCLUDES_${VP}}
    PARENT_SCOPE
)

set(ADD_PUBLIC_DEFINITIONS_${VP}
    ${ADD_DEFINITIONS_${VP}}
    PARENT_SCOPE
)

set(ADD_PRIVATE_DEFINITIONS_${VP}
    ${ADD_DEFINITIONS_${VP}}
    PARENT_SCOPE
)

set(ADD_PUBLIC_LINK_LIBRARIES_${VP}
    ${ADD_PUBLIC_LINK_LIBRARIES_${VP}}
    PARENT_SCOPE
)

set(FIVP_NAME "cv32e40p" PARENT_SCOPE)
set(FIVP_VP_NAME "cv32e40p-vp" PARENT_SCOPE)
set(FIVP_SOC_NAME "cv32e40p-soc" PARENT_SCOPE)
set(N_FIVP_TRANSMUXER_TLM_SOCKETS 2 PARENT_SCOPE)
