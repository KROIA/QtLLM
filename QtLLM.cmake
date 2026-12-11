## description: Library to add a Large Language Model Interface. Specific tools can be implemented that can be called by the LLM

function(dep LIBRARY_MACRO_NAME SHARED_LIB STATIC_LIB STATIC_PROFILE_LIB INCLUDE_PATHS)
    # Define the git repository and tag to download from
    set(LIB_NAME QtLLM)
    set(LIB_MACRO_NAME QTLLM_LIBRARY_AVAILABLE)
    set(GIT_REPO https://github.com/KROIA/QtLLM.git)
    set(GIT_TAG main)
	set(NO_EXAMPLES True)	
	set(NO_UNITTESTS True)
	set(ADDITIONAL_INCLUDE_PATHS )

	# ---- Library settings ----
	# Copy the OpenSSL DLLs Qt needs for https next to the programs.
	# OFF if your application ships OpenSSL its own way.
	set(QTLLM_DEPLOY_OPENSSL ON)

	# ---- Toolboxes (content configuration): edit ON/OFF ----
	# Scripting (QtLLM::Scripting): the model writes one script instead of
	# many tool calls. OFF: the ScriptHost library and the Qt module Qml are
	# not fetched or linked; QTLLM_HAS_SCRIPTING is 0 in code.
	set(QTLLM_TOOLBOX_SCRIPTING ON)
	# Files: the tools convert_image, create_pdf, read_zip/create_zip and
	# read_pdf. OFF: no miniz, no QtPdf; QTLLM_HAS_FILE_TOOLBOX is 0 in code.
	# read_pdf only exists when the Qt module Pdf is installed.
	set(QTLLM_TOOLBOX_FILES ON)

	downloadStandardLibrary()
endfunction()

dep(DEPENDENCY_NAME_MACRO 
    DEPENDENCIES_FOR_SHARED_LIB 
    DEPENDENCIES_FOR_STATIC_LIB 
    DEPENDENCIES_FOR_STATIC_PROFILE_LIB 
    DEPENDENCIES_INCLUDE_PATHS)