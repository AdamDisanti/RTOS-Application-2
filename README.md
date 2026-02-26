Application 2
2-22-26
Adam Disanti
5474081

Overview
-This project expands Application 1 by adding a light sensor task alongside the LED beacon and console status tasks. The goal is to observe preemptive scheduling on a single core comparing vTaskDelay() vs vTaskDelayUntil(). The sensor task runs at a fixed 500ms period and has the highest priority so it can preempt the other tasks when needed.

## Engineering Analysis (Discussion Questions)
#1. Task Timing and Jitter
-In this application, the sensor task has the most consistent period because it uses vTaskDelayUntil(), which schedules the next wakeup based on an absolute reference time, not “sleep N ms from now.” This prevents drift from accumulating and keeps sensor sampling close to exactly every 500ms.
-The LED blink and print tasks use vTaskDelay(), which is a relative delay. That means the task waits “about N ms after it finishes its work.” If the task gets delayed by another task running first (like the high-priority sensor task), the LED/print timing can show small variations (jitter) and long-term drift.
-If LED or print becomes ready at the same moment the sensor task becomes ready, the scheduler will run the sensor task first because it has higher priority. That can slightly delay when the LED toggles or when the print happens. The sensor period is consistently stable running at 500ms. I tested this using the wokwi timer. The LED drifts as expected and goes out of sync with the period of the printing/sensor reading. The printing happens every 1 second. It also drifts from the overall time. For example, I paused the program as soon as I saw message 12 print and the program timer reads 12.6 seconds instead of exactly 12. The same trend happens on message 15. The expected time is 15 seconds however the timer reads 15.4 seconds.

#2. Priority-Based Preemption
-The system demonstrates priority-based preemption because the sensor task has the highest priority and runs on the same core as the other tasks. When the sensor task unblocks (every 500ms), the scheduler chooses it over the print/LED tasks if they are also Ready at that time.
1) Print task is running or about to run.
2) Sensor task reaches its 500ms boundary and becomes ready.
3) Sensor task has higher priority. FreeRTOS switches to the sensor task. 
4) Sensor task runs quickly, prints alert/debug if needed, then blocks again.
5) Print task continues after.
-The sensor task does not wait. When it becomes ready it runs first (preempt), then the lower-priority task continues after the sensor blocks. This can somewhat be seen in the simulation. As described in question 1, the blinking LED and the printed messages become out of sync. Sensor readings, printing, and LED blinking happen at the same time because the LED period is 500ms, the printing is 1 second, and the sensor reading is 500ms. Since they can all trigger at the same time, the sensor always goes first since it is higher priority which causes the LED and print messages to go out of sync.

#3. Effect of Task Execution Time
-If the sensor task takes ~300ms of CPU time every cycle, the lower-priority tasks (LED and print) would still run, but they would have less available CPU time, so they may become delayed more often. The LED might blink slightly late or the print might appear less regular.
-If the sensor task sometimes takes longer than its period (e.g., >500ms), then it cannot finish before the next scheduled sampling time. In real-time terms, that means the sensor task is missing deadlines. The system have sensor outputs that are late or skipped entirely. The LED toggles would be delayed significantly and print messages would be delayed or clumped together. It would appear like the entire system is lagging because the CPU would be held hostage in that task. Lower-priority tasks get starved and eventually the high-priority task cannot meet its own schedule 
Possible design options if this were to happen:
-reduce sensor computation cost (simpler math, fewer prints, smaller averaging window)
-lower the sensor rate (increase period)
-move some work to a lower-priority task
-use more than 1 core 

#4. vTaskDelay vs vTaskDelayUntil
-vTaskDelay() waits for a relative amount of time starting when the delay call happens. If the task runs slightly late (because another task preempted it), that lateness can accumulate across loops and cause drift as explained in previous questions. This is fine for “soft timing” tasks like printing or a status LED.
-vTaskDelayUntil() is designed for periodic tasks. It uses a saved wake time and a fixed period to wake the task on a stable schedule. This keeps the sensor sampling rate consistent at 500ms. This is important because sensor readings are meaningful only if taken at predictable intervals.
-LED blinking is less strict than sensor sampling in this assignment. If the LED is a little off occasionally, it still looks like regular blinking. But if the sensor sampling timing drifts, it can distort the interpretation of the environment. Depending on the importance of a sensor in the system, sensor failure can cause catastrophic failure for the entire system.

#5. Thematic Integration Reflection
-The LED task represents a spacecraft status beacon or “system heartbeat.” It gives a quick visual indicator that the system is running.
-The print task represents periodic telemetry status messages sent to the ground (system alive, counters, timestamps). This is useful but not the most time-critical function.
-The sensor task represents a light intensity monitor for the spacecraft environment. Too high of a light reading can indicate a solar flare event. Since that could require immediate attention it makes sense for this task to have the highest priority.
-Solar flare detection is more urgent than console logging and a blinking LED indicator. The sensor task being highest priority ensures it runs on time even if other tasks are ready.

#6. Bonus — Starvation Experiment
-We can do a starvation experiment is to remove the blocking call from the sensor task so it never yields. For example, we can comment out the vTaskDelayUntil() line and let the sensor task loop continuously printing. This makes the high-priority task stay ready all the time. This will cause it to hog the CPU and starve the lower-priority tasks. When we comment out the line, the console floods with sensor messages, the LED stops blinking, and the print task can no longer be seen in the console.
-This demonstrates starvation caused by a high-priority task that never blocks.
-Bonus part in code is on line 208. 

# AI citation
I started by outlining the context (Space Systems from application 1) and the goals of Application 2 (preemptive scheduling and sensor integration). I provided the requirements and my Application 1 approach, then asked AI for help structuring Application 2 with the required three tasks, correct use of vTaskDelay() vs vTaskDelayUntil(), and task pinning/priority behavior. AI also helped explain why vTaskDelayUntil() is preferred for fixed-period sensor sampling and how priority-based preemption should appear in the console output ordering. I now understand that we might not always want to use vTaskDelayUnitl() for all tasks in a system. For example, the LED is not a time sensitive task that needs to run on the exact same interval every time. The LED task can use vTaskDelay() and drift slightly. As long as the LED blinks consistently on an interval of around 500ms, it will always look the same to the viewer.
