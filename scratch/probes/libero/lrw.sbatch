#!/bin/bash
#SBATCH --job-name=lrw
#SBATCH --time=00:50:00
#SBATCH --gpus-per-node=1
#SBATCH --ntasks=8
#SBATCH --cpus-per-task=2
#SBATCH --output=%x-%j.out
# usage: sbatch [--partition ...] lrw.sbatch  (env: ENVS, RES, DUTY, SECS)
source ~/libero-prof/venv/bin/activate
cd ~/libero-prof
export MUJOCO_GL=egl PYOPENGL_PLATFORM=egl CUDA_DEVICE_ORDER=PCI_BUS_ID PYTHONPATH=$HOME/libero-prof/LIBERO:${PYTHONPATH:-}
echo "HOST $(hostname) JOB $SLURM_JOB_ID CVD=${CUDA_VISIBLE_DEVICES:-unset}"
nvidia-smi -L
nvidia-smi --query-gpu=name,driver_version,pci.bus_id,clocks.max.sm --format=csv,noheader
python libero_render_wait.py all --envs ${ENVS:-4} --res ${RES:-128} --duty ${DUTY:-1.0} --secs ${SECS:-15} --startup ${STARTUP:-45} \
  --out lrw_${SLURM_JOB_ID}.json 2>&1 | grep -v -E 'robosuite WARNING|Gym has been|Please upgrade|migration guide|datasets path|using task orders'
echo DONE
