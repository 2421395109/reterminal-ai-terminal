
import serial, time
s = serial.Serial("/dev/ttyUSB0", 115200, timeout=1)
time.sleep(1)
s.reset_input_buffer()
s.write(b'S')
time.sleep(1)
s.close()
