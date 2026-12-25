#!/bin/bash
# Build a minimal LIBERO env (env + rendering only) in a venv. Run on a login node.
set -u
cd ~/libero-prof
python3 -m venv venv || exit 1
source venv/bin/activate
pip install -q --upgrade pip wheel setuptools==69.5.1
pip install -q "numpy<2" mujoco==2.3.7 robosuite==1.4.0 bddl==1.0.1 easydict==1.9 opencv-python-headless==4.8.1.78 \
  gym==0.25.2 einops future cloudpickle matplotlib pyyaml h5py imageio termcolor 2>&1 | tail -5
pip install -q torch 2>&1 | tail -3
pip install -q --no-deps -e LIBERO 2>&1 | tail -3
# LIBERO asks for input on first import to set its config path; pre-seed it.
mkdir -p ~/.libero
cat > ~/.libero/config.yaml <<EOF
benchmark_root: $HOME/libero-prof/LIBERO/libero/libero
bddl_files: $HOME/libero-prof/LIBERO/libero/libero/bddl_files
init_states: $HOME/libero-prof/LIBERO/libero/libero/init_files
datasets: $HOME/libero-prof/LIBERO/libero/datasets
assets: $HOME/libero-prof/LIBERO/libero/libero/assets
EOF
pip list 2>/dev/null | grep -i -E 'mujoco|robosuite|bddl|torch|numpy|libero'
echo SETUP_DONE
