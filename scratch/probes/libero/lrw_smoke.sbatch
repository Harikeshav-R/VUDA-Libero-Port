#!/bin/bash
#SBATCH --job-name=lrwsmoke
#SBATCH --time=00:10:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=4
#SBATCH --cpus-per-task=2
#SBATCH --output=%x-%j.out
source ~/libero-prof/venv/bin/activate
cd ~/libero-prof
export MUJOCO_GL=egl PYOPENGL_PLATFORM=egl PYTHONPATH=$HOME/libero-prof/LIBERO:${PYTHONPATH:-}
nvidia-smi --query-gpu=name,driver_version,pci.bus_id --format=csv,noheader
EP=$(( $(date +%s%N) + 60*1000000000 ))
python libero_render_wait.py env --epoch $EP --secs 5 --out smoke_env.json 2>&1 | tail -30
echo "--- result"; cat smoke_env.json 2>/dev/null; echo
EP=$(( $(date +%s%N) + 90*1000000000 ))
python libero_render_wait.py policy --epoch $EP --secs 5 --out smoke_pol.json 2>&1 | tail -15
echo "--- result"; cat smoke_pol.json 2>/dev/null; echo
