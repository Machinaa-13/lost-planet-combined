"""Run Probe.java headless (read-only) on LP1. Usage: python py/probe_lp1.py cmds.txt out.txt"""
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from run_function_map import ghidra

ghidra("Probe.java", sys.argv[1], sys.argv[2], proj="LP1", program="LostPlanetDX10.exe", log_name="Probe-LP1.log")
