"""在独立的本机 ROS Master 下检查节点启动、配置加载和三路订阅。

发布模拟车辆消息，核对播放和取消事件，验证方向切换、故障屏蔽、抢占和断流恢复。
"""

import json
import os
import pathlib
import queue
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import xmlrpc.client


def wait_until(condition):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        if condition():
            return
        time.sleep(0.02)
    raise RuntimeError("ROS connection timed out")


def stop(process):
    if process.poll() is None:
        process.send_signal(signal.SIGINT)
        process.wait(timeout=8)


def check_startup(uri, binary, config):
    # 正式节点只做启动检查，整个阶段不发布模拟车辆数据。
    master = xmlrpc.client.ServerProxy(uri)
    name = "/audioplay_node"
    inputs = {"/plc_res_nav_data", "/nav_data", "/state"}

    def subscriptions():
        registered = master.getSystemState("/test")[2][1]
        return {topic for topic, nodes in registered if name in nodes}

    # 首次直接运行时没有 ~config_file，验证 rosrun 使用的包路径回退逻辑。
    direct = subprocess.Popen([binary])
    try:
        wait_until(lambda: inputs <= subscriptions())
    finally:
        stop(direct)
    wait_until(lambda: master.lookupNode("/test", name)[0] != 1)

    command = ["roslaunch", "--wait", "audioplay", "audioplay.launch"]
    launch = subprocess.Popen(command)
    try:
        wait_until(lambda: inputs <= subscriptions())
        path = master.getParam("/test", name + "/config_file")[2]
        if not path.endswith("/audioplay/config/audioplay.json"):
            raise AssertionError("Unexpected default config path: %s" % path)
    finally:
        stop(launch)
    wait_until(lambda: master.lookupNode("/test", name)[0] != 1)

    # 指定外部配置主动关闭语音，检查正式节点确实加载了指定文件。
    config.write_text(json.dumps({"audio": {"enabled": False}, "policy": {}, "voices": {}}))
    disabled = subprocess.Popen(command + ["config_file:=" + str(config)],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        wait_until(lambda: master.lookupNode("/test", name)[0] == 1)
        if inputs & subscriptions():
            raise AssertionError("Disabled node subscribed to vehicle inputs")
    finally:
        stop(disabled)
    output = disabled.stdout.read()
    if disabled.returncode or "AudioPlay disabled by configuration: " + str(config) not in output:
        raise AssertionError(output)
    wait_until(lambda: master.lookupNode("/test", name)[0] != 1)


def check_topics(binary, config):
    import rospy
    from common_msgs.msg import nav_data, plc_res_nav_data
    from vda5050_msgs.msg import State, Error

    rospy.init_node("audioplay_test")
    plc = rospy.Publisher("/plc_res_nav_data", plc_res_nav_data, queue_size=10)
    nav = rospy.Publisher("/nav_data", nav_data, queue_size=10)
    state = rospy.Publisher("/state", State, queue_size=10)
    events = queue.Queue()

    def observe():
        for line in node.stdout:
            if line.startswith(("PLAY ", "CANCEL")):
                events.put(line.strip())

    def expect(text):
        event = events.get(timeout=3)
        if event != text:
            raise AssertionError((text, event))

    def keep_publishing(*sources):
        # 测试配置的超时为 1 秒，持续刷新指定来源，让其余话题独立超时。
        deadline = time.monotonic() + 1.4
        while time.monotonic() < deadline:
            for publisher, message in sources:
                publisher.publish(message)
            time.sleep(0.03)

    node = subprocess.Popen([binary, "_config_file:=" + str(config)], stdout=subprocess.PIPE, text=True)
    threading.Thread(target=observe, daemon=True).start()
    try:
        wait_until(lambda: all(pub.get_num_connections() for pub in (plc, nav, state)))
        # PLC 警告位全部置位也不能抢占正常运行提示。
        frame = plc_res_nav_data(status_auto_manual=1, capacity_remain=80, v_x=0.3, warn_info=-1)
        plc.publish(frame)
        expect("PLAY running")

        # 左转时遇障停车，恢复后的反向小角速度不能触发旧的左转提示。
        frame.w = 0.2
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY left")
        frame.status_avoid = 1
        frame.v_x = 0
        frame.w = 0
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY obstacle")
        frame.status_avoid = 0
        frame.v_x = 0.3
        frame.w = -0.08
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY running")
        frame.w = 0

        # 低频 State 中的重复故障和速度不应覆盖 PLC。
        state.publish(State(paused=True, errors=[Error(errorType="COMMON_ERROR", errorDescription="1")]))
        expect("CANCEL")
        state.publish(State(paused=False))
        expect("PLAY running")

        frame.error_normal = 0x12
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY touch")
        nav.publish(nav_data(flag_enable_func=2))
        expect("CANCEL")
        expect("PLAY cart")
        nav.publish(nav_data(flag_enable_func=10))
        expect("CANCEL")
        expect("PLAY running")
        nav.publish(nav_data(flag_enable_func=0))
        expect("CANCEL")
        expect("PLAY touch")

        # mute 时更改 PLC，解除后应恢复当前急停。
        nav.publish(nav_data(flag_enable_func=4))
        expect("CANCEL")
        frame.error_normal = 1
        plc.publish(frame)
        # 保持全局静音时，急停也不能触发新的播放请求。
        try:
            event = events.get(timeout=0.2)
        except queue.Empty:
            pass
        else:
            raise AssertionError(event)
        nav.publish(nav_data())
        expect("PLAY emergency")
        frame.error_normal = 0
        frame.id_error_device = 9
        frame.error_code_device = -1
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY drive")
        frame.id_error_device = 0
        plc.publish(frame)
        expect("CANCEL")
        expect("PLAY running")

        nav.publish(nav_data(id_voice=56, error_list_epc=["ERROR_SYSTEM", "ERROR_CPU_USAGE"]))
        expect("CANCEL")
        expect("PLAY rosnode")
        nav.publish(nav_data(error_code=-32768))
        expect("CANCEL")
        expect("PLAY ipc15")
        nav.publish(nav_data(id_voice=57, error_list_epc=["ERROR_SYSTEM", "ERROR_CPU_USAGE"]))
        expect("CANCEL")
        expect("PLAY running")
        state.publish(State(errors=[Error(errorType="ERROR_RCS_TASK")]))
        expect("CANCEL")
        expect("PLAY task")
        state.publish(State())
        expect("CANCEL")
        expect("PLAY running")

        # 重复的相同帧只刷新 PLC 时间。随后只更新其他来源，速度必须过期。
        keep_publishing((plc, frame))
        if not events.empty():
            raise AssertionError(events.get())
        keep_publishing((nav, nav_data()), (state, State()))
        expect("CANCEL")
        plc.publish(frame)
        expect("PLAY running")

        # NAV 断流时清除 IPC、EPC 和 56，保留触边、料车屏蔽和有效的 State 故障。
        nav_fault = nav_data(flag_enable_func=0x0A, error_code=-32768, id_voice=56,
                             error_list_epc=["ERROR_LASER"])
        task_fault = State(paused=True, errors=[Error(errorType="ERROR_RCS_TASK")])
        nav.publish(nav_fault)
        expect("CANCEL")
        expect("PLAY ipc15")
        frame.error_normal = 0x12
        keep_publishing((plc, frame), (state, task_fault))
        expect("CANCEL")
        expect("PLAY task")
        state.publish(State())
        expect("CANCEL")
        expect("PLAY running")

        # NAV 恢复后，同一故障应重新生效。
        nav.publish(nav_fault)
        expect("CANCEL")
        expect("PLAY ipc15")
        masked = nav_data(flag_enable_func=0x0A)
        nav.publish(masked)
        expect("CANCEL")
        expect("PLAY running")
        state.publish(task_fault)
        expect("CANCEL")
        expect("PLAY task")

        # State 单独断流后，任务异常和暂停都应解除，恢复时重新应用。
        keep_publishing((plc, frame), (nav, masked))
        expect("CANCEL")
        expect("PLAY running")
        state.publish(task_fault)
        expect("CANCEL")
        expect("PLAY task")

        # 两路同时断流，保留全局静音。解除静音后应直接播报当前 PLC 急停。
        nav.publish(nav_data(flag_enable_func=0x04))
        expect("CANCEL")
        frame.error_normal = 1
        keep_publishing((plc, frame))
        if not events.empty():
            raise AssertionError(events.get())
        nav.publish(nav_data())
        expect("PLAY emergency")
    finally:
        stop(node)
        rospy.signal_shutdown("done")
    if node.returncode:
        raise RuntimeError("Node exited with code %s" % node.returncode)


def run(root):
    # 不复用整车 ROS Master，也不更改工作区配置或用户日志。
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    uri = "http://127.0.0.1:%d" % port
    os.environ.pop("ROS_HOSTNAME", None)
    os.environ.update(ROS_MASTER_URI=uri, ROS_IP="127.0.0.1", ROS_HOME=str(root))
    master = subprocess.Popen(["roscore", "-p", str(port)])

    def ready():
        try:
            return xmlrpc.client.ServerProxy(uri).getPid("/test")[0] == 1
        except OSError:
            return False

    try:
        wait_until(ready)
        binary = sys.argv[1]
        config = root / "vehicle.json"
        check_startup(uri, binary, config)

        # 指定不存在或损坏的配置时必须启动失败，不能悄悄使用包内默认值。
        config = root / "invalid.json"
        for invalid in (None, "{"):
            if invalid:
                config.write_text(invalid)
            result = subprocess.run([binary, "_config_file:=" + str(config)], timeout=5)
            if result.returncode != 1:
                raise AssertionError("Invalid configuration was accepted")

        config = root / "topics.json"
        voices = {"running": "running", "emergency_stop": "emergency", "fault:common/1": "touch",
                  "turn_left": "left", "obstacle": "obstacle",
                  "fault:common/4": "cart", "fault:device/9/65535": "drive", "fault:task/rcs": "task",
                  "fault:epc/ERROR_ROSNODE": "rosnode", "fault:ipc/ERROR_NAVI_ARRIVE_NOT_FINISH": "ipc15"}
        config.write_text(json.dumps({"audio": {}, "policy": {"input_timeout_ms": 1000},
                                      "voices": {key: {"text": text} for key, text in voices.items()}}))
        check_topics(binary, config)
    finally:
        stop(master)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="audioplay-topics-") as directory:
        run(pathlib.Path(directory))
