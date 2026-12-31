#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************

# The vendor root of docs/design/install_from_scratch.md: write yours here if you chose another.
export VENDOR_ROOT="${VENDOR_ROOT:-$HOME/dev/vendor}"
export DDS_ROOT=$VENDOR_ROOT/opendds
export OPENDDS_INSTALL_DIR=$VENDOR_ROOT/install/opendds
export ACE_ROOT=$OPENDDS_INSTALL_DIR
export TAO_ROOT=$OPENDDS_INSTALL_DIR
export PATH=$OPENDDS_INSTALL_DIR/bin:$PATH
export COIN_OR_INSTALL_DIR=$VENDOR_ROOT/install/coin-dip-batch
export LD_LIBRARY_PATH=$COIN_OR_INSTALL_DIR/lib:$OPENDDS_INSTALL_DIR/lib
export ZIMPL_INSTALL_DIR=$VENDOR_ROOT/install/zimpl
export PATH=$ZIMPL_INSTALL_DIR/bin:$PATH
export ZIMPL_LIB_INSTALL_DIR=$VENDOR_ROOT/install/zimpl-lib
export ZIMPL_LIB_SRC_DIR=$VENDOR_ROOT/src/zimpl-lib
export LD_LIBRARY_PATH="$ZIMPL_LIB_INSTALL_DIR/lib:$LD_LIBRARY_PATH"
export HIGHS_INSTALL_DIR=$VENDOR_ROOT/install/highs
# GPU hosts only, OPTIONAL (the install page's cuOpt section): enable the next two lines once it is done.
# export PF_CUOPT_LIB=$HOME/dev/venvs/cuopt/lib/python3.12/site-packages/libcuopt/lib64/libcuopt.so
# export LD_PRELOAD=$HOME/dev/venvs/cuopt/lib/python3.12/site-packages/nvidia/cu13/lib/libcudart.so.13
export HIGHS_TSAN_INSTALL_DIR=$VENDOR_ROOT/install/highs-tsan
